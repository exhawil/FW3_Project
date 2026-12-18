"""Generate TextView's read-only syntax catalog from a SciTE src directory."""
import json
import re
import sys
from pathlib import Path

source, output = map(Path, sys.argv[1:])
files = sorted(source.glob("*.properties"))
lexer_source = source.parent.parent / "lexilla" / "lexers"
lexer_header = lexer_source.parent / "include" / "SciLexer.h"
if not lexer_header.is_file():
    lexer_source = Path(__file__).parent / "vendor" / "lexilla" / "lexers"
    lexer_header = lexer_source.parent / "include" / "SciLexer.h"
lexer_pattern = re.compile(r'\bLexerModule\s+lm\w+\(\s*SCLEX_\w+\s*,\s*[^,]+,\s*"([^"]+)"')
lexer_files = {}
for file in lexer_source.glob("*.cxx"):
    code = file.read_text(encoding="utf-8", errors="replace")
    lexer_files.update({name: code for name in lexer_pattern.findall(code)})
variable = re.compile(r"\$\(([^()]+)\)")
settings = {}
notes = {}


def read(path):
    local = {}
    line = ""
    comment = ""
    for physical in path.read_text(encoding="utf-8-sig", errors="replace").splitlines():
        if not line and physical.startswith("#"):
            comment = physical.lstrip("# ")
            continue
        line += physical
        if line.endswith("\\"):
            line = line[:-1] + " "
            continue
        if "=" in line and line and not line[0].isspace():
            key, value = line.split("=", 1)
            local[key] = value.strip()
            if key.startswith("style."):
                notes[key] = comment
        line = comment = ""
    return local


for file in files:
    if file.name != "Embedded.properties":
        settings.update(read(file))


def expand(value, depth=0):
    if depth == 16:
        return ""
    return variable.sub(lambda match: expand(settings.get(match[1], ""), depth + 1), value)


def pattern(value):
    return ";".join(dict.fromkeys(piece.lower() for piece in expand(value).split(";") if piece))


def quoted(value, wide=False):
    chunks = [value[i:i+960] for i in range(0, len(value), 960)] or [""]
    return "\n        ".join(("L" if wide else "") + json.dumps(chunk, ensure_ascii=False)
                              for chunk in chunks)


def make_profile(label, lexer, masks, words=(), options=()):
    return (label, lexer, masks, list(words), list(options))


def words_for(masks):
    return [expand(settings.get(f"keywords{str(i) if i > 1 else ''}.{masks}", ""))
            for i in range(1, 10)]


def properties_for(lexer):
    return [(key, expand(value)) for key, value in sorted(settings.items())
            if (key.startswith("lexer." + lexer + ".") or key.startswith("fold." + lexer + "."))
            and re.fullmatch(r"[\w.]+", key)]


labels = {}
for key, value in settings.items():
    if key.startswith("*language."):
        parts = expand(value).split("|")
        if len(parts) > 1:
            labels[parts[1].lower()] = parts[0].replace("&", "")

profiles = []
lookup = {}
for key, lexer in settings.items():
    if not key.startswith("lexer.") or lexer not in lexer_files:
        continue
    masks = key[6:]
    matches = pattern(masks)
    if not matches or matches == "*":
        continue
    ident = next((mask[2:] for mask in matches.split(";") if re.fullmatch(r"\*\.[\w+-]+", mask)), "")
    variable_name = re.fullmatch(r"\$\((?:file\.)?patterns\.([^()]+)\)", masks)
    label = labels.get(ident) or (variable_name[1] if variable_name else lexer).replace("_", " ").title()
    words = words_for(masks)
    options = properties_for(lexer)
    if lexer == "cpp" and "*.cpp" in matches.split(";"):
        # Lexilla assigns primary keywords, secondary keywords and global classes separate styles.
        builtin_types = set(("auto bool char char8_t char16_t char32_t double float int long short signed "
                             "unsigned void wchar_t _Bool _Complex _Imaginary _BitInt __int8 __int16 "
                             "__int32 __int64 __int128").split())
        words[0] = " ".join(word for word in words[0].split() if word not in builtin_types)
        words[1] = " ".join(sorted(builtin_types)) + (
            " byte size_t ssize_t ptrdiff_t nullptr_t int8_t int16_t int32_t int64_t "
            "uint8_t uint16_t uint32_t uint64_t intptr_t uintptr_t intmax_t uintmax_t "
            "string wstring u8string u16string u32string string_view wstring_view "
            "array vector deque list map multimap unordered_map set multiset unordered_set "
            "pair tuple optional variant span unique_ptr shared_ptr weak_ptr function "
            "filesystem path error_code exception runtime_error thread mutex atomic "
            "BOOL BYTE DWORD DWORD_PTR HANDLE HBRUSH HDC HFONT HICON HINSTANCE HKEY HMODULE HWND "
            "HRESULT LPARAM LPCSTR LPCWSTR LRESULT LONG LONG_PTR POINT RECT SIZE UINT UINT_PTR "
            "ULONG ULONG_PTR WCHAR WORD WPARAM"
        )
        words[3] = "TRUE FALSE NULL INVALID_HANDLE_VALUE MAX_PATH WM_APP WM_USER WM_PAINT WM_COMMAND WM_CREATE WM_DESTROY"
        options.extend([("styling.within.preprocessor", "1"), ("lexer.cpp.escape.sequence", "1")])
    profile = make_profile(label, lexer, matches, words, options)
    profiles.append(profile)
    for mask in matches.split(";"):
        lookup.setdefault(mask, profile)

# Dialects and common file names absent from the upstream catalog.
def extend(label, matches, base, words="", options=()):
    orig = lookup.get(base)
    if not orig:
        raise ValueError(base)
    _, lexer, _, keyword_sets, opts = orig
    keyword_sets = list(keyword_sets)
    keyword_sets[0:1] = [(keyword_sets[0] if keyword_sets else "") + " " + words]
    return make_profile(label, lexer, matches, keyword_sets, [*opts, *options])


extras = [
    extend("Python", "*.py;*.pyw;*.pyi;*.pyx;*.pxd;*.pxi;sconstruct;sconscript", "*.py",
           "async await", [("lexer.python.strings.f.pep.701", "1")]),
    extend("PowerShell", "*.ps1;*.psm1;*.psd1", "*.ps1", "class enum using workflow parallel sequence"),
    extend("JavaScript", "*.js;*.mjs;*.cjs;*.jsx;*.es;*.qml", "*.js", "async await const let null undefined"),
    extend("TypeScript", "*.ts;*.tsx;*.mts;*.cts", "*.js",
           "abstract any as asserts bigint declare enum infer interface is keyof module namespace never "
           "number object override readonly satisfies string symbol type unknown"),
    extend("CSS", "*.css", "*.css"),
    extend("SCSS", "*.scss;*.sass", "*.css", options=[("lexer.css.scss.language", "1")]),
    extend("Less", "*.less", "*.css", options=[("lexer.css.less.language", "1")]),
    extend("HTML", "*.html;*.htm;*.vue;*.svelte;*.astro;*.shtml;*.hbs;*.mustache", "*.html"),
    extend("XML", "*.xml;*.svg;*.xhtml;*.xaml;*.xsl;*.xslt;*.xsd;*.rss;*.atom;*.plist;*.wsdl;*.kml;*.gpx;"
           "*.csproj;*.vcxproj;*.fsproj;*.slnx;*.resx;*.props;*.targets;*.ps1xml;*.wxs;*.wxi", "*.xml"),
    extend("JSON", "*.json;*.jsonc;*.jsonl;*.ndjson;*.webmanifest;*.geojson;*.ipynb", "*.json",
           options=[("lexer.json.allow.comments", "1")]),
    make_profile("TOML", "toml", "*.toml;cargo.lock;poetry.lock;uv.lock;pipfile",
                 ("true false",)),
    extend("YAML", "*.yaml;*.yml", "*.yaml"),
    extend("Markdown", "*.fw3doc;*.md;*.markdown;*.mdown;*.mkd;*.mkdn;*.mkdown;*.mdwn;*.rmd;*.qmd", "*.md"),
    extend("Shell", "*.bash;*.zsh;*.sh;.bashrc;.bash_profile;.zshrc;.zprofile;.profile;.xprofile;configure", "*.sh"),
    extend("Dockerfile", "dockerfile;containerfile;dockerfile.*;containerfile.*;*.dockerfile", "*.sh",
           "ADD ARG CMD COPY ENTRYPOINT ENV EXPOSE FROM HEALTHCHECK LABEL MAINTAINER ONBUILD RUN SHELL STOPSIGNAL USER VOLUME WORKDIR"),
    extend("INI / properties", "*.cfg;*.ini;*.env;.env;.env.*;.editorconfig;.gitconfig;*.gitconfig;*.service;*.desktop;*.gitmodules", "*.ini"),
    extend("Make", "makefile;gnumakefile;makefile.*;*.mk;*.mak", "makefile"),
    extend("CMake", "cmakelists.txt;*.cmake", "*.cmake"),
    make_profile("Nix", "nix", "*.nix"),
    make_profile("Julia", "julia", "*.jl",
                 ("abstract baremodule begin break catch const continue do else elseif end export false finally "
                  "for function global if import in let local macro module mutable primitive quote return struct "
                  "true try type using where while",)),
    make_profile("Dart", "dart", "*.dart",
                 ("abstract as assert async await break case catch class const continue default deferred do dynamic "
                  "else enum export extends extension external factory false final finally for function get hide if "
                  "implements import in interface is late let library mixin new null of on operator part required "
                  "return set show static super switch sync this throw true try typedef var void while with yield",)),
    make_profile("Zig", "zig", "*.zig;*.zon",
                 ("addrspace align allowzero and anyframe anytype asm async await break callconv catch comptime const "
                  "continue defer else enum errdefer error export extern fn for if inline linksection noalias noinline "
                  "nosuspend opaque or orelse packed pub resume return struct suspend switch test threadlocal try "
                  "union unreachable usingnamespace var volatile while",)),
    make_profile("GDScript", "gdscript", "*.gd",
                 ("and as assert await break breakpoint class class_name const continue elif else enum extends for func "
                  "if in is match namespace not or pass preload return self signal static super var while yield",)),
    make_profile("Translation catalog", "po", "*.po;*.pot"),
    make_profile("BibTeX", "bib", "*.bib"),
    make_profile("LaTeX", "latex", "*.latex;*.sty;*.cls;*.ltx;*.dtx;*.ins"),
    make_profile("Literate Haskell", "literatehaskell", "*.lhs"),
    make_profile("SQL Server", "mssql", "*.tsql"),
    make_profile("MySQL", "mysql", "*.mysql"),
    make_profile("PHP", "phpscript", "*.phps"),
    make_profile("Abaqus APDL", "apdl", "*.apdl"),
    make_profile("Asymptote", "asy", "*.asy"),
    make_profile("EDIFACT", "edifact", "*.edi;*.edifact;*.edifact.txt"),
    make_profile("X12", "x12", "*.x12"),
    make_profile("DMIS", "DMIS", "*.dmi;*.dms"),
    make_profile("DMAP", "DMAP", "*.dmap"),
    make_profile("Clarion", "clarion", "*.clw;*.inc.clw"),
    make_profile("GUI4CLI", "gui4cli", "*.gc"),
    make_profile("KVIrc", "kvirc", "*.kvs"),
    make_profile("Eiffel", "eiffelkw", "*.ecf.e"),
    make_profile("Fortran compiler listing", "fcST", "*.fcst"),
    make_profile("Stata", "stata", "*.ado;*.doh;*.mata"),
    make_profile("TADS 3", "tads3", "*.t;*.t3m"),
    make_profile("Take Command", "tcmd", "*.btm"),
    make_profile("PowerBASIC", "powerbasic", "*.pbi"),
    make_profile("PL/M", "PL/M", "*.plm"),
    make_profile("SINEX", "sinex", "*.snx;*.ssc;*.sinex"),
    make_profile("Magik", "magiksf", "*.magik"),
    make_profile("Progress ABL", "abl", "*.w;*.abl"),
    make_profile("Motorola 68k Assembler", "a68k", "*.a68k;*.m68k"),
]
profiles = extras + profiles

style_colors = {}
for key, raw in settings.items():
    match = re.fullmatch(r"style\.([^.]+)\.(\d+)", key)
    if not match or match[1] == "*" or int(match[2]) > 255:
        continue
    note = notes.get(key, "").lower()
    raw = raw.lower()
    props = expand(settings[key]).lower()
    fore = re.search(r"fore:#([0-9a-f]{6})", props)
    role = "normal"
    if re.search(r"comment|doc.?string", note) or "colour.comment" in raw:
        role = "comment"
    elif re.search(r"error|invalid|unclosed|unterminated|deleted|removed", note):
        role = "error"
    elif re.search(r"string|quote|heredoc|here.?string|character literal|regex|added", note):
        role = "string"
    elif re.search(r"\b(number|numeric|integer|float|hex)\b", note):
        role = "number"
    elif re.search(r"operator|delimiter|punctuation", note):
        role = "punctuation"
    elif re.search(r"keyword|built.?in|storage|type|statement|function|class|command|preprocessor|declaration|heading|tag", note):
        role = "keyword"
    elif re.search(r"variable|attribute|parameter|property|key\b|field|identifier|escape|macro|section|entity", note):
        role = "identifier"
    elif fore and fore[1] not in {"000000", "ffffff", "808080", "7f7f7f"}:
        red, green, blue = bytes.fromhex(fore[1])
        role = ("comment" if green > max(red, blue) * 1.5 else "string" if red > blue * 1.5
                else "identifier" if blue > 0 else "number")
    if role != "normal" or "bold" in props.split(",") or "italics" in props.split(","):
        style_colors[match[1], int(match[2])] = (role, "bold" in props.split(","), "italics" in props.split(","))

constants = re.findall(r"^#define (SCE_[A-Z0-9_]+) (\d+)$", lexer_header.read_text(), re.M)
for lexer, code in lexer_files.items():
    used = set(re.findall(r"\bSCE_[A-Z0-9_]+\b", code))
    for symbol, value in constants:
        if symbol not in used or (lexer, int(value)) in style_colors:
            continue
        suffix = symbol.split("_", 2)[-1]
        checks = (
            ("comment", r"COMMENT"),
            ("error", r"ERROR|INVALID|UNTERMINATED|UNTERMIN|BAD"),
            ("keyword", r"KEYWORD|^WORD$|^WORD[0-9]|DIRECTIVE|INSTRUCTION|PREPROC|^TAG$"),
            ("string", r"STRING|CHARACTER|REGEX|QUOTE|HERE_"),
            ("number", r"NUMBER|FLOAT|INTEGER|BINARY|DATETIME"),
            ("identifier", r"VARIABLE|IDENTIFIER|ATTRIBUTE|_KEY$|^KEY$|FUNCTION|TABLE|LABEL"),
            ("punctuation", r"OPERATOR|SYMBOL|PUNCTUATION|DELIMITER"),
        )
        role = next((name for name, expression in checks if re.search(expression, suffix)), None)
        if role:
            style_colors[lexer, int(value)] = (role, role == "keyword", False)

# Explicitly use the style IDs from SciLexer.h for these widely used languages.
for lexer, groups in {
    "powershell": {"comment": [1, 13, 16], "string": [2, 3, 14, 15], "number": [4],
                   "identifier": [5, 11, 12], "punctuation": [6], "keyword": [8, 9, 10]},
    "python": {"comment": [1, 12], "string": [3, 4, 6, 7, 16, 17, 18, 19], "number": [2],
               "punctuation": [10], "keyword": [5, 8, 9, 14], "identifier": [15, 20], "error": [13]},
    "diff": {"comment": [1], "keyword": [2, 3, 4], "error": [5, 8, 10], "string": [6, 9, 11], "number": [7]},
}.items():
    for role, ids in groups.items():
        for style in ids:
            style_colors[lexer, style] = (role, role == "keyword", False)

with output.open("w", encoding="utf-8", newline="\n") as out:
    out.write("// Generated from SciTE 5.6.9 properties by make-syntax-catalog.py.\n")
    out.write("constexpr SyntaxProfile catalog[]{\n")
    for label, lexer, masks, words, options in profiles:
        opts = "".join(f"{name}={value}\n" for name, value in options if value)
        while words and not words[-1].strip():
            words.pop()
        out.write("    {" + ", ".join([quoted(label, True), quoted(lexer), quoted(masks, True)]) + ",\n")
        out.write("     {" + ", ".join(quoted(" ".join(word.split())) for word in words) + "}, " + quoted(opts) + "},\n")
    out.write("};\nconstexpr StyleSpec styleCatalog[]{\n")
    for (lexer, style), (role, bold, italic) in sorted(style_colors.items()):
        out.write(f'    {{"{lexer}", {style}, ui::SyntaxColor::{role}, {str(bold).lower()}, {str(italic).lower()}}},\n')
    out.write("};\n")
