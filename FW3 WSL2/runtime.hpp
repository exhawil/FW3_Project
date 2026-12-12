#pragma once
#include "Fw3Data.hpp"
#include <functional>
#include <vector>

using Text = std::wstring;
using Progress = std::function<void(int,const Text&,const Text&)>;
enum class Preset { automatic, cpu };
inline constexpr auto group = L"FW3 WSL2";
inline constexpr auto distro = L"FW3-WSL2";
inline constexpr auto url = L"http://127.0.0.1:8188/";
std::filesystem::path home();
bool installed();
bool platform();
bool running();
bool fastMode();
using LineHandler = std::function<void(const std::string&)>;
DWORD torchAdapter(const Text& script,const Text& argument,const LineHandler& line);
Text modelCommand(const Text& action,const Progress& report);
std::vector<Text> apps();
Text perform(const Text& action, const Progress& report, Preset preset=Preset::automatic);
bool openComfyWindow();
void closeComfyWindows();
