#include <windows.h>
#include "transfer.hpp"
#include "transfer_records.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>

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
                   L"  fw3lan send [--progress] [--retry] [--limit-kib <rate>] <IPv4> <path> [path ...]\n"
                   L"  fw3lan receive [folder] [--once] [--progress] [--items <1,3,...>]\n"
                   L"  fw3lan name [display name | --reset]\n"
                   L"  fw3lan history                       List recent transfers\n"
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

std::vector<size_t> selected_items(std::wstring_view input) {
    std::vector<size_t> indexes;
    while (!input.empty()) {
        const auto separator = input.find(L',');
        const auto field = input.substr(0, separator);
        size_t number{};
        if (field.empty()) return {};
        for (const wchar_t digit : field) {
            if (digit < L'0' || digit > L'9') return {};
            const auto value = static_cast<size_t>(digit - L'0');
            if (number > (std::numeric_limits<size_t>::max() - value) / 10) return {};
            number = number * 10 + value;
        }
        if (!number) return {};
        indexes.push_back(number - 1);
        if (separator == input.npos) {
            std::ranges::sort(indexes);
            if (std::ranges::adjacent_find(indexes) != indexes.end()) return {};
            return indexes;
        }
        input.remove_prefix(separator + 1);
    }
    return {};
}

std::wstring history_line(const transfer::TransferRecord& record) {
    return transfer::record_time(record) + L"\t" + (record.incoming ? L"received" : L"sent") + L"\t" +
           (record.success ? L"ok" : L"failed") + L"\t" + record.peer + L"\t" +
           std::to_wstring(record.bytes) + L"\t" + std::to_wstring(record.seconds) + L"\t" +
           record.path.native() + L"\t" + record.status + L"\n";
}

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
        if (command == L"history" && argc == 2) {
            for (const auto& record : transfer::read_records(transfer::data_folder()))
                print(STD_OUTPUT_HANDLE, history_line(record));
            return 0;
        }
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
            bool report = false;
            transfer::SendOptions options;
            int address = 2;
            while (address < argc && std::wstring_view(argv[address]).starts_with(L"--")) {
                const std::wstring_view flag = argv[address++];
                if (flag == L"--progress" && !report) {
                    report = true;
                } else if (flag == L"--retry" && !options.reconnectAttempts) {
                    options.reconnectAttempts = 3;
                } else if (flag == L"--limit-kib" && !options.bytesPerSecond && address < argc) {
                    const auto rate = transfer::parse_rate_limit(argv[address++]);
                    if (!rate) {
                        print(STD_ERROR_HANDLE, L"--limit-kib requires an integer from 64 to 1048576.\n");
                        return 2;
                    }
                    options.bytesPerSecond = static_cast<std::uint64_t>(*rate) * 1024;
                } else {
                    help(STD_ERROR_HANDLE);
                    return 2;
                }
            }
            if (argc <= address + 1) {
                help(STD_ERROR_HANDLE);
                return 2;
            }
            const transfer::Network network;
            options.identityFolder = transfer::data_folder();
            options.retrying = [](unsigned attempt) {
                print(STD_ERROR_HANDLE, L"Reconnecting (" + std::to_wstring(attempt) + L"/3)\n");
            };
            std::vector<transfer::fs::path> paths;
            for (int index = address + 1; index < argc; ++index) paths.emplace_back(argv[index]);
            ProgressLog log;
            std::optional<size_t> current;
            double elapsed{};
            try {
                transfer::send_batch(argv[address], paths, stop, [&](const auto& info) {
                    elapsed = info.elapsed;
                    if (report) log(info);
                }, options, [&](size_t index) { current = index; elapsed = 0; },
                [&](size_t index, const auto& result) {
                    transfer::append_record(options.identityFolder, {std::time(nullptr), false, true, argv[address],
                                            argv[address], paths[index], L"완료", result.bytes, elapsed, {}});
                    current.reset();
                    print(STD_OUTPUT_HANDLE, result_line(L"sent", result));
                });
            } catch (const transfer::Error& error) {
                transfer::append_record(options.identityFolder, {std::time(nullptr), false, false, argv[address],
                                        argv[address], paths[error.item.value_or(current.value_or(0))], error.message, 0, elapsed, {}});
                throw;
            }
            return 0;
        }
        if (command == L"receive") {
            bool once = false, received = false, report = false;
            std::vector<size_t> selection;
            transfer::fs::path folder;
            for (int index = 2; index < argc; ++index) {
                const std::wstring_view argument = argv[index];
                if (argument == L"--once" && !once) once = true;
                else if (argument == L"--progress" && !report) report = true;
                else if (argument == L"--items" && selection.empty() && index + 1 < argc) {
                    selection = selected_items(argv[++index]);
                    if (selection.empty()) {
                        print(STD_ERROR_HANDLE, L"--items requires distinct positive item numbers.\n");
                        return 2;
                    }
                }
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
            callbacks.identityFolder = transfer::data_folder();
            callbacks.discoveryFailed = [](std::wstring_view error) {
                print(STD_ERROR_HANDLE, std::wstring(error) + L"\n");
            };
            ProgressLog log;
            std::optional<transfer::Offer> current;
            double elapsed{};
            bool published{};
            callbacks.progress = [&](const auto& info) {
                elapsed = info.elapsed;
                published = info.complete;
                if (report) log(info);
            };
            callbacks.accept = [&](const transfer::Offer&, std::stop_token, const transfer::ConnectionAlive&) {
                return selection.empty() || selection.front() == 0;
            };
            callbacks.acceptBatch = [&](const auto& offers, std::stop_token, const transfer::ConnectionAlive&) {
                std::vector<bool> choices(offers.size());
                for (size_t index = 0; index < offers.size(); ++index) {
                    if (!selection.empty() && !std::ranges::binary_search(selection, index)) continue;
                    choices[index] = true;
                    if (once) break;
                }
                return choices;
            };
            callbacks.started = [&](const auto& offer) {
                current = offer;
                elapsed = 0;
                published = false;
            };
            callbacks.ready = [] { print(STD_ERROR_HANDLE, L"Listening on TCP/UDP 47639\n"); };
            callbacks.completed = [&](const transfer::Result& result) {
                if (current)
                    transfer::append_record(callbacks.identityFolder, {std::time(nullptr), true, true, current->sender,
                                            current->address, result.path, L"완료", result.bytes, elapsed, current->deviceId});
                current.reset();
                print(STD_OUTPUT_HANDLE, result_line(L"received", result));
                received = true;
                if (once) cancel.request_stop();
            };
            callbacks.failed = [&](std::wstring_view message) {
                if (current && !published) {
                    transfer::append_record(callbacks.identityFolder, {std::time(nullptr), true, false, current->sender,
                                            current->address, current->name, std::wstring(message), current->size,
                                            elapsed, current->deviceId});
                    current.reset();
                }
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
