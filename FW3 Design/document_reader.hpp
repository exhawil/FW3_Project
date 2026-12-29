#pragma once
#include "design.hpp"
#include <windows.h>
#include <winrt/base.h>
#include <charconv>
#include <cmath>
#include <deque>
#include <unordered_map>

// File-local UTF-8 reader. Values and object names live only during read().
// A subtree occupies a contiguous interval; skipping it costs one index load.
namespace fw3::design::file_json {
struct Invalid {};
class Reader {
    struct Token {
        const std::wstring* key{};
        unsigned next{},size{};
        union { double number; unsigned offset; };
        char type{};
    };
    std::string_view input;
    static constexpr size_t maxTokens=2'000'000;
    size_t at{},totalPoints{};
    std::vector<Token> tape;
    std::unordered_map<std::string_view,std::wstring> names;
    std::deque<std::wstring> decoded;
    std::vector<Contours> contours;
    char peek() const { return at<input.size()?input[at]:'\0'; }
    void space() {
        while (at<input.size()) {
            const auto c=input[at];
            if (c!=' ' && c!='\n' && c!='\t' && c!='\r') break;
            ++at;
        }
    }
    bool take(char c) {
        space();
        if (peek()!=c) return false;
        ++at;
        return true;
    }
    void require(char c) { if (!take(c)) throw Invalid{}; }
    static bool digit(char c) {return c>='0' && c<='9';}
    double number() {
        const size_t start=at;
        if (peek()=='-') ++at;
        if (!digit(peek())) throw Invalid{};
        if (peek()=='0') ++at;
        else while (digit(peek())) ++at;
        if (peek()=='.') {
            ++at;
            if (!digit(peek())) throw Invalid{};
            while (digit(peek())) ++at;
        }
        if (peek()=='e' || peek()=='E') {
            ++at;
            if (peek()=='-' || peek()=='+') ++at;
            if (!digit(peek())) throw Invalid{};
            while (digit(peek())) ++at;
        }
        double n{};
        auto last=input.data()+at;
        const auto [end,err]=std::from_chars(input.data()+start,last,n);
        if (end!=last || err!=std::errc{} || !std::isfinite(n)) throw Invalid{};
        return n;
    }
    // Decode quoted strings only when needed. Validate escapes and UTF-16
    // surrogate pairs even in fields that this version does not consume.
    std::wstring_view string(Token& t,bool key) {
        require('"');
        const auto start=at;
        size_t chunk=at;
        std::wstring out;
        bool escaped=false;
        const auto append=[&] {
            if (at>chunk) out+=std::wstring_view(winrt::to_hstring(input.substr(chunk,at-chunk)));
        };
        const auto hex=[&] {
            unsigned code=0;
            for (int j=0;j<4;++j) {
                char c=peek();
                if (digit(c)) code=16*code+c-'0';
                else if (c>='a' && c<='f') code=16*code+c-'a'+10;
                else if (c>='A' && c<='F') code=16*code+c-'A'+10;
                else throw Invalid{};
                ++at;
            }
            return static_cast<wchar_t>(code);
        };
        while (peek()!='"') {
            if (static_cast<unsigned char>(peek())<32) throw Invalid{};
            if (peek()!='\\') {++at;continue;}
            escaped=true;
            append();
            ++at;
            char c=peek();
            ++at;
            switch(c) {
            case '"':case '/':case '\\':out+=c;break;
            case 'b':out+=L'\b';break;
            case 'f':out+=L'\f';break;
            case 'n':out+=L'\n';break;
            case 'r':out+=L'\r';break;
            case 't':out+=L'\t';break;
            case 'u': {
                auto unit=hex();
                if (IS_LOW_SURROGATE(unit)) throw Invalid{};
                out+=unit;
                if (IS_HIGH_SURROGATE(unit)) {
                    if (input.substr(at,2)!="\\u") throw Invalid{};
                    at+=2;
                    unit=hex();
                    if (!IS_LOW_SURROGATE(unit)) throw Invalid{};
                    out+=unit;
                }
                break;
            }
            default:throw Invalid{};
            }
            chunk=at;
        }
        if (escaped) append();
        const auto text=input.substr(start,at-start);
        ++at;
        if (key && text.size()>1024) throw Invalid{};
        if (escaped) {
            t.type='s'; t.offset=static_cast<unsigned>(decoded.size());
            decoded.push_back(std::move(out));
            if (key) t.key=&decoded.back();
            return decoded.back();
        }
        t.offset=static_cast<unsigned>(start);
        t.size=static_cast<unsigned>(text.size());
        if (!key) return {};
        auto [it,inserted]=names.try_emplace(text);
        if (inserted) {
            if (names.size()>4096) throw Invalid{};
            it->second=winrt::to_hstring(text);
        }
        t.key=&it->second;
        return it->second;
    }
    void read_path(Token& token) {
        if (contours.size()>=maxShapes) throw Invalid{};
        token.type='p';
        token.offset=static_cast<unsigned>(contours.size());
        auto& paths=contours.emplace_back();
        size_t count{};
        require('[');
        do {
            require('[');
            auto& path=paths.emplace_back();
            do {
                if (++count>maxContourPoints || ++totalPoints>4'000'000) throw Invalid{};
                require('[');space();
                const double x=number();
                require(',');space();
                const double y=number();
                require(']');
                path.push_back({x,y});
            } while (take(','));
            if (path.size()<3) throw Invalid{};
            require(']');
        } while (take(','));
        require(']');
    }
    void parse(unsigned depth,const std::wstring* key=nullptr) {
        if (depth>32 || tape.size()>=maxTokens) throw Invalid{};
        const auto pos=tape.size();
        tape.emplace_back();
        Token t{};
        t.key=key;
        space();
        t.type=peek();
        if (t.type=='[' && key && *key==L"contours") read_path(t);
        else if (t.type=='{' || t.type=='[') {
            const bool object=t.type=='{';
            const auto close=object?'}':']';
            ++at;
            if (!take(close)) {
                do {
                    const std::wstring* field=nullptr;
                    if (object) {
                        if (t.size>=128) throw Invalid{};
                        Token name{};
                        auto value=string(name,true);
                        for (size_t i=pos+1;i<tape.size();i=tape[i].next)
                            if (name.key==tape[i].key || value==*tape[i].key) throw Invalid{};
                        field=name.key;
                        require(':');
                    } else if (key && *key==L"shapes" && t.size>=maxShapes) throw Invalid{};
                    parse(depth+1,field);
                    ++t.size;
                } while (take(','));
                require(close);
            }
        } else if (t.type=='"') string(t,false);
        else if (t.type=='n'||t.type=='t'||t.type=='f') {
            const std::string_view word=t.type=='n'?"null":t.type=='t'?"true":"false";
            if (!input.substr(at).starts_with(word)) throw Invalid{};
            at+=word.size();
        } else {
            t.type='#';
            t.number=number();
        }
        t.next=static_cast<unsigned>(tape.size());
        tape[pos]=t;
    }
public:
    class Value {
        Reader* file{};
        unsigned id{};
        const Token& token() const {if (!file) throw Invalid{};return file->tape[id];}
        Value check(char type) const {if (token().type!=type) throw Invalid{};return *this;}
        Value field(std::wstring_view name) const {
            if (!file) return {};
            check('{');
            for (auto i=id+1;i<token().next;i=file->tape[i].next)
                if (*file->tape[i].key==name) return {file,i};
            return {};
        }
        Value at_index(unsigned n) const {
            if (n>=Size()) throw Invalid{};
            auto i=id+1;
            while (n--) i=file->tape[i].next;
            return {file,i};
        }
    public:
        Value()=default;
        Value(Reader* owner,unsigned index):file(owner),id(index){}
        Value begin() const {check('[');return {file,id+1};}
        Value end() const {return {file,token().next};}
        Value operator*() const {return *this;}
        Value& operator++() {id=token().next;return *this;}
        bool operator!=(Value other) const {return id!=other.id;}
        unsigned Size() const {return check('[').token().size;}
        bool HasKey(std::wstring_view name) const {return field(name).file!=nullptr;}
        Value GetObject() const {return check('{');}
        Value GetArray() const {return check('[');}
        Value GetArrayAt(unsigned i) const {return at_index(i).GetArray();}
        Value GetNamedArray(std::wstring_view key) const {return field(key).GetArray();}
        Value GetNamedObject(std::wstring_view key) const {return field(key).GetObject();}
        Value GetNamedObject(std::wstring_view key,Value other) const {
            auto v=field(key);return v.file?v.GetObject():other;
        }
        double GetNumber() const {return check('#').token().number;}
        double GetNumberAt(unsigned n) const {return at_index(n).GetNumber();}
        double GetNamedNumber(std::wstring_view key) const {return field(key).GetNumber();}
        double GetNamedNumber(std::wstring_view key,double other) const {
            auto v=field(key);return v.file?v.GetNumber():other;
        }
        bool GetNamedBoolean(std::wstring_view key) const {
            const auto type=field(key).token().type;
            if (type!='t' && type!='f') throw Invalid{};
            return type=='t';
        }
        bool GetNamedBoolean(std::wstring_view key,bool other) const {
            return HasKey(key)?GetNamedBoolean(key):other;
        }
        std::wstring GetString() const {
            auto& t=token();
            if (t.type=='s') return file->decoded[t.offset];
            check('"');
            return std::wstring(winrt::to_hstring(file->input.substr(t.offset,t.size)));
        }
        std::wstring GetNamedString(std::wstring_view key) const {return field(key).GetString();}
        std::wstring GetNamedString(std::wstring_view key,const wchar_t* other) const {
            auto v=field(key);return v.file?v.GetString():std::wstring(other);
        }
        bool missing_or_null(std::wstring_view key) const {
            auto v=field(key);return !v.file || v.token().type=='n';
        }
        Contours take_contours() const {
            auto v=field(L"contours").check('p');
            return std::move(file->contours[v.token().offset]);
        }
    };
    static constexpr size_t preflightBytes=maxTokens;
    explicit Reader(std::string_view src):input(src) {
        if (src.empty() || src.size()>maxFileBytes ||
            !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,src.data(),static_cast<int>(src.size()),nullptr,0)) throw Invalid{};
        tape.reserve(std::min<size_t>(131072,src.size()/10+1));
        parse(0);
        space();
        if (at!=input.size()) throw Invalid{};
    }
    Value root() {return Value(this,0).GetObject();}
};
} // namespace fw3::design::file_json
