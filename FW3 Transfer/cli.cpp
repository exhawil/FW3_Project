#include <windows.h>
#include "transfer.hpp"

#include <cstdio>

namespace transfer = fw3::transfer;

namespace {

std::stop_source cancel;

BOOL WINAPI interrupt(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    cancel.request_stop();
    return TRUE;
}

void print(DWORD channel, std::wstring_view value) {
    const HANDLE output = GetStdHandle(channel);
    DWORD mode{}, written{};
    if (GetConsoleMode(output, &mode)) {
        WriteConsoleW(output, value.data(), static_cast<DWORD>(value.size()), &written, nullptr);
    } else {
        const auto encoded = transfer::utf8(value);
        WriteFile(output, encoded.data(), static_cast<DWORD>(encoded.size()), &written, nullptr);
    }
}

void help(DWORD channel) {
    print(channel, L"FW3 Transfer\n"
                   L"  fw3lan peers                         Discover nearby PC names and IPv4 addresses\n"
                   L"  fw3lan send [--progress] <IPv4> <path> [path ...]\n"
                   L"  fw3lan receive [folder] [--once] [--progress]\n"
                   L"  fw3lan name [display name | --reset]\n"
                   L"  fw3lan --help\n\n"
                   L"Close the GUI from the tray before running receive. Ctrl+C stops the receiver.\n"
                   L"The default destination is Documents\\FW3 Data\\FW3 Transfer\\Received.\n"
                   L"Folder transfers require FW3 Transfer 1.1 or later on both PCs.\n"
                   L"--progress reports the current file, bytes and speeds on standard error.\n"
                   L"Output is UTF-8 TSV when redirected. Transfers report total and resumed bytes.\n");
}

std::wstring result_line(const wchar_t* operation, const transfer::Result& result) {
    return std::wstring(operation) + L"\t" + std::to_wstring(result.bytes) + L"\t" +
           std::to_wstring(result.resumed) + L"\t" + result.path.native() + L"\n";
}

class ProgressLog {
public:
    void operator()(const transfer::ProgressInfo& state) {
        const auto now = GetTickCount64();
        if (!state.complete && previous_ && now - previous_ < 500) return;
        previous_ = state.complete ? 0 : now;
        print(STD_ERROR_HANDLE, state.file + L"  " + std::to_wstring(state.done) + L" / " +
              std::to_wstring(state.total) + L" B  current " +
              transfer::format_progress_bytes(state.currentRate) + L"/s  average " +
              transfer::format_progress_bytes(state.averageRate) + L"/s\n");
    }
private:
    ULONGLONG previous_{};
};

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    if (argc == 1 || (argc == 2 && std::wstring_view(argv[1]) == L"--help")) {
        help(STD_OUTPUT_HANDLE);
        return 0;
    }
    const std::wstring_view command = argv[1];
    const auto stop = cancel.get_token();
    SetConsoleCtrlHandler(interrupt, TRUE);
    try {
        if (command == L"peers" && argc == 2) {
            const transfer::Network network;
            for (const auto& peer : transfer::discover(stop))
                print(STD_OUTPUT_HANDLE, peer.address + L"\t" + peer.name + L"\n");
            return stop.stop_requested() ? 130 : 0;
        }
        if (command == L"name" && (argc == 2 || argc == 3)) {
            const auto folder = transfer::data_folder();
            if (argc == 3) {
                const std::wstring_view value = argv[2];
                transfer::save_pc_name(folder, value == L"--reset" ? std::wstring_view{} : value);
            }
            const auto saved = transfer::read_pc_name(folder);
            print(STD_OUTPUT_HANDLE, (saved.empty() ? transfer::default_pc_name() : saved) + L"\n");
            return 0;
        }
        if (command == L"send" && argc >= 4) {
            const bool report = std::wstring_view(argv[2]) == L"--progress";
            const int address = report ? 3 : 2;
            if (argc <= address + 1) {
                help(STD_ERROR_HANDLE);
                return 2;
            }
            const transfer::Network network;
            transfer::Progress progress;
            if (report) progress = ProgressLog{};
            for (int index = address + 1; index < argc; ++index)
                print(STD_OUTPUT_HANDLE, result_line(L"sent", transfer::send(argv[address], argv[index], stop, progress)));
            return 0;
        }
        if (command == L"receive" && argc <= 5) {
            bool once = false, received = false, report = false;
            transfer::fs::path folder;
            for (int index = 2; index < argc; ++index) {
                const std::wstring_view argument = argv[index];
                if (argument == L"--once" && !once) once = true;
                else if (argument == L"--progress" && !report) report = true;
                else if (!argument.empty() && !argument.starts_with(L"--") && folder.empty()) folder = argument;
                else {
                    help(STD_ERROR_HANDLE);
                    return 2;
                }
            }
            if (folder.empty()) folder = transfer::data_folder() / L"Received";
            const transfer::Network network;
            transfer::AdvertisedName name(transfer::read_pc_name(transfer::data_folder()));
            transfer::Receiver callbacks;
            callbacks.name = &name;
            if (report) callbacks.progress = ProgressLog{};
            callbacks.accept = [](const transfer::Offer&, std::stop_token, const transfer::ConnectionAlive&) {
                return true;
            };
            callbacks.ready = [] { print(STD_ERROR_HANDLE, L"Listening on TCP/UDP 47639\n"); };
            callbacks.completed = [&](const transfer::Result& result) {
                print(STD_OUTPUT_HANDLE, result_line(L"received", result));
                received = true;
                if (once) cancel.request_stop();
            };
            callbacks.failed = [](std::wstring_view message) {
                print(STD_ERROR_HANDLE, std::wstring(message) + L"\n");
            };
            transfer::receive(folder, stop, callbacks);
            return once && !received ? 130 : 0;
        }
        help(STD_ERROR_HANDLE);
        return 2;
    } catch (const transfer::Error& error) {
        print(STD_ERROR_HANDLE, error.message + L"\n");
    } catch (const std::exception& error) {
        print(STD_ERROR_HANDLE, transfer::wide(error.what()) + L"\n");
    }
    return stop.stop_requested() ? 130 : 1;
}
