#include "image.hpp"
#include "../FW3 UI_Core/Fw3Json.hpp"
#include "image_save.hpp"
#include "associations.hpp"
#include "viewer.hpp"
#include "immich.hpp"
#include "Fw3PreviewWire.hpp"
#include <shlobj.h>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <algorithm>

namespace imageview {
namespace {
constexpr char help[] =
    "FW3 ImageView\n"
    "  fw3image open FILE [--page N | --entry NAME]\n"
    "  fw3image gallery PAGE  (1-based, ordered FIV1 catalog on stdin, requests on stdout)\n"
    "  fw3image open FOLDER\n"
    "  fw3image follow FILE.png|FOLDER (pipe UTF-8 PNG filenames, @progress 0..100, @status PERCENT ELAPSED_MS STAGE or @idle, @preview JPEG hex with @preview+ chunks and @preview-end)\n"
    "  fw3image list ARCHIVE\n"
    "  fw3image info FILE [--page N | --entry NAME]\n"
    "  fw3image preview FILE WIDTH HEIGHT [--page N | --entry NAME]\n"
    "  fw3image preview --stdin WIDTH HEIGHT --bytes N  (1..104857600 encoded bytes)\n"
    "      Writes a binary FWP1 header and top-down BGRA pixels.\n"
    "  fw3image save FILE --output FILE [--page N | --entry NAME]\n"
    "      [--scale PERCENT] [--interpolation METHOD] [--overwrite]\n"
    "      METHOD: auto|nearest|linear|cubic|area|fsr|artcnn|spanv2\n"
    "      JPEG/WebP: --quality 1..100     WebP: --lossless\n"
    "      JPEG: --subsampling auto|444|422|420\n"
    "      PNG: --interlace, --png-filter auto|none\n"
    "      TIFF: --compression lzw|zip|none     BMP: --alpha\n"
    "  fw3image register | unregister\n"
    "  fw3image immich --help\n"
    "  fw3image --help\n"
    "list and info write UTF-8 JSON. Archive page numbers start at 1.\n"
    "Save uses the output extension (PNG, JPEG, TIFF, BMP, WebP).\n"
    "Scale preserves the aspect ratio. The default is 100 percent.\n";

using fw3::json::utf8;
constexpr auto json_string = fw3::json::quote;

void print_error(const wchar_t* message) {
    const auto console = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode = 0, written = 0;
    if (GetConsoleMode(console, &mode)) {
        std::wstring text(message);
        text += L"\r\n";
        WriteConsoleW(console, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    } else std::fprintf(stderr, "%s\n", utf8(message).c_str());
}

void list(const std::vector<Item>& items) {
    std::fputs("{\"version\":1,\"pages\":[", stdout);
    size_t page = 0;
    for (const auto& item : items) {
        if (page) std::fputc(',', stdout);
        const auto name = json_string(item.name);
        std::printf("{\"page\":%zu,\"entry\":%s}", ++page, name.c_str());
    }
    std::fputs("]}\n", stdout);
}

struct ComApartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComApartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

void info(const fs::path& path, Content* content, std::wstring_view name, size_t page, size_t pages) {
    const ComApartment com;
    if (FAILED(com.status)) throw Error{L"Windows image codecs could not be initialized."};
    Decoder decoder;
    const auto size = decoder.info(path, content);
    const auto file = json_string(name);
    std::printf("{\"version\":1,\"name\":%s,\"page\":%zu,\"pages\":%zu,"
                "\"width\":%u,\"height\":%u,\"frames\":%u}\n",
                file.c_str(), page, pages, size.width, size.height, size.frames);
}

DWORD positive_number(std::wstring_view text, DWORD maximum, const wchar_t* error) {
    DWORD value = 0;
    for (const auto character : text) {
        if (character < L'0' || character > L'9' || value > (maximum - (character - L'0')) / 10)
            throw UsageError{error};
        value = value * 10 + (character - L'0');
    }
    if (!value) throw UsageError{error};
    return value;
}

Content preview_input(DWORD length) {
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    const auto type = GetFileType(input);
    if (type != FILE_TYPE_PIPE && type != FILE_TYPE_DISK)
        throw UsageError{L"Redirect an encoded image to stdin."};
    Content result{std::make_unique_for_overwrite<unsigned char[]>(length), length};
    for (DWORD offset = 0; offset < length;) {
        DWORD received{};
        if (!ReadFile(input, result.bytes.get() + offset, std::min<DWORD>(65536, length - offset), &received, nullptr)
            || !received) throw Error{L"Incomplete image on stdin."};
        offset += received;
    }
    return result;
}

void image_preview(int argc, wchar_t** argv) {
    namespace wire = fw3::preview_wire;
    if (argc != 3 && argc != 5) throw UsageError{L"Use fw3image preview FILE WIDTH HEIGHT [--page N | --entry NAME]."};
    const auto width = positive_number(argv[1], wire::maxSide, L"Invalid preview width.");
    const auto height = positive_number(argv[2], wire::maxSide, L"Invalid preview height.");
    fs::path path;
    Content content;
    if (argc == 5 && std::wstring_view(argv[0]) == L"--stdin" && std::wstring_view(argv[3]) == L"--bytes") {
        content = preview_input(positive_number(argv[4], wire::maxInputBytes, L"Invalid image byte count."));
    } else {
        wchar_t* args[]{argv[0], argc == 5 ? argv[3] : nullptr, argc == 5 ? argv[4] : nullptr};
        const auto target = parse_target(argc - 2, args);
        path = fs::absolute(target.path).lexically_normal();
        if (is_archive(path)) {
            if (!target.selection.specified()) throw UsageError{L"Specify --page N or --entry NAME for archive previews."};
            ArchiveJob job;
            Archive archive;
            const auto items = archive.open(job, path);
            content = archive.read(items[select_page(items, target.selection)].index);
        }
    }
    const ComApartment com;
    if (FAILED(com.status)) throw Error{L"Windows image codecs could not be initialized."};
    Decoder decoder;
    const auto image = decoder.read(path, content.bytes ? &content : nullptr,
                                    {static_cast<LONG>(width), static_cast<LONG>(height)});
    DIBSECTION dib{};
    if (!image || GetObjectW(image->bitmap, sizeof(dib), &dib) != sizeof(dib) || !dib.dsBm.bmBits ||
        dib.dsBm.bmWidthBytes != image->width * 4) throw Error{L"Could not create the preview bitmap."};
    const wire::ImageHeader header{wire::imageMagic, static_cast<uint32_t>(image->width),
                                  static_cast<uint32_t>(image->height), image->alpha ? 1u : 0u};
    if (!wire::write_image(header,dib.dsBm.bmBits,image->bytes())) throw Error{L"Could not write the preview."};
}

void save_file(int argc, wchar_t** argv) {
    namespace ui = fw3::ui;
    using namespace save;
    if (!argc || !*argv[0]) throw UsageError{L"Use fw3image save FILE --output FILE."};
    ui::SaveSelection output;
    wchar_t* targetArguments[]{argv[0], nullptr, nullptr};
    int targetCount = 1;
    std::vector<std::wstring_view> seen;
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view flag = argv[i];
        if (std::find(seen.begin(), seen.end(), flag) != seen.end())
            throw UsageError{L"Save options can only be specified once."};
        seen.push_back(flag);
        if (flag == L"--overwrite") { output.replace = true; continue; }
        if (flag == L"--lossless") { output.options.push_back({webpLossless, 1}); continue; }
        if (flag == L"--interlace") { output.options.push_back({interlace, 1}); continue; }
        if (flag == L"--alpha") { output.options.push_back({bmpAlpha, 1}); continue; }
        if (++i >= argc || !*argv[i] || std::wstring_view(argv[i]).starts_with(L"--"))
            throw UsageError{L"A save option is missing its value."};
        const std::wstring_view argument = argv[i];
        if (flag == L"--output") output.path = argv[i];
        else if (flag == L"--page" || flag == L"--entry") {
            if (targetCount != 1) throw UsageError{L"Use either --page or --entry."};
            targetArguments[1] = argv[i - 1];
            targetArguments[2] = argv[i];
            targetCount = 3;
        } else if (flag == L"--scale") {
            output.scale = positive_number(argument, 1000, L"Scale must be from 1 to 1000 percent.");
        } else if (flag == L"--interpolation") {
            using Method = ui::SaveInterpolation;
            if (argument == L"auto") output.interpolation = Method::automatic;
            else if (argument == L"nearest") output.interpolation = Method::nearest;
            else if (argument == L"linear") output.interpolation = Method::linear;
            else if (argument == L"cubic") output.interpolation = Method::cubic;
            else if (argument == L"area") output.interpolation = Method::area;
            else if (argument == L"fsr") output.interpolation = Method::fsr;
            else if (argument == L"artcnn") output.interpolation = Method::artcnn;
            else if (argument == L"spanv2") output.interpolation = Method::spanv2;
            else throw UsageError{L"Unknown interpolation. Run fw3image --help."};
        } else if (flag == L"--quality") {
            output.options.push_back({quality, positive_number(argument, 100, L"Quality must be from 1 to 100.")});
        } else if (flag == L"--subsampling") {
            if (argument == L"auto") output.options.push_back({subsampling, WICJpegYCrCbSubsamplingDefault});
            else if (argument == L"444") output.options.push_back({subsampling, WICJpegYCrCbSubsampling444});
            else if (argument == L"422") output.options.push_back({subsampling, WICJpegYCrCbSubsampling422});
            else if (argument == L"420") output.options.push_back({subsampling, WICJpegYCrCbSubsampling420});
            else throw UsageError{L"Use --subsampling auto, 444, 422, or 420."};
        } else if (flag == L"--png-filter") {
            if (argument == L"auto") output.options.push_back({pngFilter, WICPngFilterAdaptive});
            else if (argument == L"none") output.options.push_back({pngFilter, WICPngFilterNone});
            else throw UsageError{L"Use --png-filter auto or none."};
        } else if (flag == L"--compression") {
            if (argument == L"lzw") output.options.push_back({compression, WICTiffCompressionLZW});
            else if (argument == L"zip") output.options.push_back({compression, WICTiffCompressionZIP});
            else if (argument == L"none") output.options.push_back({compression, WICTiffCompressionNone});
            else throw UsageError{L"Use --compression lzw, zip, or none."};
        } else throw UsageError{L"Unknown save option. Run fw3image --help."};
    }
    if (output.path.empty()) throw UsageError{L"A destination is required. Use --output FILE."};
    auto target = parse_target(targetCount, targetArguments);
    target.path = fs::absolute(target.path).lexically_normal();
    output.path = fs::absolute(output.path).lexically_normal();
    auto extension = output.path.extension().native();
    if (_wcsicmp(extension.c_str(), L".jpeg") == 0) extension = L".jpg";
    if (_wcsicmp(extension.c_str(), L".tiff") == 0) extension = L".tif";
    const auto& config = image_save_dialog();
    const auto format = std::find_if(config.formats.begin(), config.formats.end(), [&](const ui::SaveFormat& item) {
        return extension.size() > 1 && _wcsicmp(extension.c_str() + 1, item.extension) == 0;
    });
    if (format == config.formats.end()) throw UsageError{L"Use a PNG, JPEG, TIFF, BMP, or WebP output extension."};
    output.format = format->id;
    for (const auto& choice : output.options) {
        if (std::none_of(format->options.begin(), format->options.end(),
                         [&](const ui::SaveOption& option) { return option.id == choice.id; }))
            throw UsageError{L"A save option is incompatible with the output format."};
    }
    if (output.value(webpLossless) && output.value(quality))
        throw UsageError{L"--quality applies to lossy WebP. Use --quality or --lossless."};
    if (output.scale <= 100 && ui::is_upscale_method(output.interpolation))
        throw UsageError{L"FSR, ArtCNN, and SPANV2 require --scale greater than 100."};
    if (!output.replace && GetFileAttributesW(long_path(output.path).c_str()) != INVALID_FILE_ATTRIBUTES)
        throw Error{L"The output already exists. Add --overwrite to replace it."};
    save_image({target.path, {}, 0, std::move(target.selection)}, output);
}
}
}

namespace imageview {
namespace {
constexpr char immichHelp[] =
    "  fw3image immich configure URL    (reads IMMICH_API_KEY)\n"
    "  fw3image immich login URL        (opens the Windows sign-in dialog)\n"
    "  fw3image immich check | albums\n"
    "  fw3image immich list [--album ID] [--name TEXT | --smart TEXT]\n"
    "                       [--from YYYY-MM-DD] [--through YYYY-MM-DD] [--favorites]\n"
    "                       [--city CITY] [--person NAME|ID] [--page N | --cursor TOKEN]\n"
    "  fw3image immich info ID | open ID\n"
    "  fw3image immich download ID FILE [--overwrite]   (FILE can be - for stdout)\n"
    "  fw3image immich favorite ID on|off\n"
    "  fw3image immich add-to-album ID ALBUM_ID\n"
    "  fw3image immich upload FILE\n";

void write_asset(const immich::Asset& item) {
    std::printf("{\"id\":%s,\"name\":%s,\"date\":%s,\"favorite\":%s}", json_string(item.id).c_str(),
                json_string(item.name).c_str(), json_string(item.date).c_str(), item.favorite ? "true" : "false");
}

int immich_command(int argc, wchar_t** argv) {
    const std::wstring_view command = argc ? argv[0] : L"--help";
    const auto usage = [] { throw UsageError{L"Run fw3image immich --help for usage."}; };
    if (command == L"--help" || command == L"-h") {
        std::fputs(immichHelp, stdout);
        return 0;
    }
    if (command == L"login") {
        if (argc != 2 || !*argv[1]) usage();
        return run_viewer(GetModuleHandleW(nullptr), SW_SHOWNORMAL, {}, {.loginUrl = argv[1]});
    }
    const bool listing = command == L"list", albums = command == L"albums", configure = command == L"configure";
    const bool open = command == L"open", info = command == L"info", download = command == L"download";
    const bool favorite = command == L"favorite", add = command == L"add-to-album", upload = command == L"upload";
    const bool check = command == L"check";
    if (!(listing || albums || configure || open || info || download || favorite || add || upload || check)) usage();
    if ((albums || check) && argc != 1) usage();
    if ((configure || open || info || upload) && argc != 2) usage();
    if ((favorite || add) && argc != 3) usage();
    if (download && (argc < 3 || argc > 4 || (argc == 4 && (std::wstring_view(argv[3]) != L"--overwrite" ||
                                                           std::wstring_view(argv[2]) == L"-")))) usage();
    if ((info || open || favorite || add || download) && !immich::valid_id(argv[1]))
        throw UsageError{L"A valid Immich asset ID is required."};
    if (add && !immich::valid_id(argv[2])) throw UsageError{L"A valid Immich album ID is required."};
    if (favorite && std::wstring_view(argv[2]) != L"on" && std::wstring_view(argv[2]) != L"off") usage();
    immich::Query query;
    unsigned page = 1;
    std::wstring cursor;
    if (listing) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring_view flag = argv[i];
            if (flag == L"--favorites") { query.favorites = true; continue; }
            if (++i >= argc || !*argv[i]) usage();
            if (flag == L"--album") query.album = argv[i];
            else if (flag == L"--name") query.name = argv[i];
            else if (flag == L"--smart") query.smart = argv[i];
            else if (flag == L"--from") query.from = argv[i];
            else if (flag == L"--through") query.through = argv[i];
            else if (flag == L"--city") query.city = argv[i];
            else if (flag == L"--person") {
                if (immich::valid_id(argv[i])) query.personId = argv[i];
                else query.person = argv[i];
            }
            else if (flag == L"--cursor") cursor = argv[i];
            else if (flag == L"--page") page = positive_number(argv[i], INT_MAX, L"Invalid page number.");
            else usage();
        }
        if ((!query.name.empty() && !query.smart.empty()) || (!query.album.empty() && !immich::valid_id(query.album)) ||
            (!query.from.empty() && !immich::valid_date(query.from)) ||
            (!query.through.empty() && !immich::valid_date(query.through)) ||
            (!query.from.empty() && !query.through.empty() && query.from > query.through) ||
            (!cursor.empty() && (cursor.size() > 2048 || query.album.empty() || !query.smart.empty() || page != 1)) ||
            (!query.album.empty() && page != 1)) usage();
    }
    if (open) return run_viewer(GetModuleHandleW(nullptr), SW_SHOWNORMAL, {}, {.photo = argv[1]});
    auto profile = configure ? std::optional(immich::Profile{argv[1], immich::environment(L"IMMICH_API_KEY")}) :
                               immich::active_profile();
    if (!profile) throw Error{L"Configure Immich in ImageView settings or run fw3image immich configure URL."};
    if (configure && profile->key.empty()) throw Error{L"Set IMMICH_API_KEY before configuring Immich."};
    immich::Client client(*profile);
    if (configure || check) {
        client.check();
        if (configure) immich::store_profile(*profile);
        std::fputs("{\"version\":1,\"connected\":true}\n", stdout);
    } else if (albums) {
        const auto items = client.albums();
        std::fputs("{\"version\":1,\"albums\":[", stdout);
        bool first = true;
        for (const auto& item : items) {
            std::printf("%s{\"id\":%s,\"name\":%s,\"cover\":%s}", first ? "" : ",", json_string(item.id).c_str(),
                        json_string(item.name).c_str(), json_string(item.cover).c_str());
            first = false;
        }
        std::fputs("]}\n", stdout);
    } else if (listing) {
        const auto result = client.photos(query, page, {}, cursor);
        std::printf("{\"version\":1,\"page\":%u,\"nextPage\":", page);
        if (result.next && result.cursor.empty()) std::printf("%u", result.next);
        else std::fputs("null", stdout);
        if (!result.cursor.empty()) std::printf(",\"nextCursor\":%s", json_string(result.cursor).c_str());
        else std::fputs(",\"nextCursor\":null", stdout);
        std::fputs(",\"photos\":[", stdout);
        bool first = true;
        for (const auto& item : result.items) {
            if (!first) std::putchar(',');
            write_asset(item);
            first = false;
        }
        std::fputs("]}\n", stdout);
    } else if (info || upload) {
        std::fputs("{\"version\":1,\"photo\":", stdout);
        write_asset(info ? client.info(argv[1]) : client.upload(argv[1]));
        std::fputs("}\n", stdout);
    } else if (favorite) client.favorite(argv[1], std::wstring_view(argv[2]) == L"on");
    else if (add) client.add_to_album(argv[1], argv[2]);
    else if (std::wstring_view(argv[2]) == L"-") {
        client.original(argv[1], [](std::span<const unsigned char> bytes) {
            if (std::fwrite(bytes.data(), 1, bytes.size(), stdout) != bytes.size())
                throw Error{L"Could not write the original to stdout."};
        });
    } else client.download(argv[1], argv[2], argc == 4);
    return std::fflush(stdout) == 0 && !std::ferror(stdout) ? 0 : 1;
}
}
}

int wmain(int argc, wchar_t** argv) {
    using namespace imageview;
    _setmode(_fileno(stdout), _O_BINARY);
    try {
        const std::wstring_view command = argc > 1 ? argv[1] : L"";
        if (command.empty() || command == L"--help" || command == L"-h") {
            std::fputs(help, stdout);
            return std::fflush(stdout) == 0 ? 0 : 1;
        }
        if (command == L"register" || command == L"unregister") {
            if (argc != 2) throw UsageError{L"Registration commands take no arguments."};
            if (command == L"register") register_associations(HKEY_CURRENT_USER, viewer_executable(true));
            else unregister_associations(HKEY_CURRENT_USER);
            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
            return 0;
        }
        if (command == L"save") {
            save_file(argc - 2, argv + 2);
            return 0;
        }
        if (command == L"preview") {
            image_preview(argc - 2, argv + 2);
            return 0;
        }
        if (command == L"gallery") {
            if (argc != 3) throw UsageError{L"gallery needs a starting page."};
            Target target{L"파일 이력",{}};
            auto& selection = target.selection;
            selection.page = positive_number(argv[2],1000000,L"Invalid gallery page.");
            selection.gallery = std::make_shared<Archive>();
            selection.gallery->connect_gallery();
            if (selection.page > selection.gallery->galleryItems.size()) throw UsageError{L"Invalid gallery page."};
            return run_viewer(GetModuleHandleW(nullptr),SW_SHOWNORMAL,std::move(target));
        }
        if (command == L"immich") return immich_command(argc - 2, argv + 2);
        const bool listing = command == L"list", metadata = command == L"info", opening = command == L"open";
        if (command.starts_with(L"-")) throw UsageError{L"Unknown option. Run fw3image --help."};
        const bool follow = command == L"follow";
        if (follow && (argc != 3 || GetFileType(GetStdHandle(STD_INPUT_HANDLE)) != FILE_TYPE_PIPE))
            throw UsageError{L"follow needs a PNG or folder and a pipe on stdin."};
        const int skip = listing || metadata || opening || follow ? 2 : 1;
        auto target = parse_target(argc - skip, argv + skip);
        target.path = fs::absolute(target.path).lexically_normal();
        const auto attributes = GetFileAttributesW(long_path(target.path).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) throw Error{L"File not found."};
        target.folder = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (target.folder && (listing || metadata)) throw Error{L"File not found."};
        if (target.folder && target.selection.specified()) throw UsageError{L"Folder view takes a path only."};
        if (follow && !target.folder && _wcsicmp(target.path.extension().c_str(), L".png"))
            throw UsageError{L"follow requires a PNG or folder."};
        if (!listing && !metadata) return run_viewer(GetModuleHandleW(nullptr), SW_SHOWNORMAL, std::move(target), {}, follow);

        if (listing && (!is_archive(target.path) || target.selection.specified()))
            throw UsageError{L"Use fw3image list ARCHIVE."};
        if (is_archive(target.path)) {
            ArchiveJob job;
            Archive archive;
            const auto items = archive.open(job, target.path);
            if (listing) list(items);
            else {
                const auto page = select_page(items, target.selection);
                auto content = archive.read(items[page].index);
                info({}, &content, items[page].name, page + 1, items.size());
            }
        } else info(target.path, nullptr, target.path.filename().native(), 1, 1);
        return std::fflush(stdout) == 0 && !std::ferror(stdout) ? 0 : 1;
    } catch (const UsageError& error) {
        print_error(error.message);
        return 2;
    } catch (const Error& error) {
        print_error(error.message);
        return 1;
    } catch (...) {
        print_error(L"The operation could not be completed.");
        return 1;
    }
}
