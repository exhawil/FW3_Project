#pragma once

#include "html_preview.hpp"
#include <optional>

struct IStream;

namespace mail::external_images {
inline constexpr size_t maxImageBytes = 16 * 1024 * 1024;
std::string message_key(const std::wstring& path,long long id,std::string_view account,std::string_view source,
                        const std::string& htmlDigest);
enum class Permission { inherit, allow, block };
Permission permission(std::string_view message) noexcept;
bool set_permission(std::string_view message,Permission value) noexcept;
std::optional<HtmlImage> load(std::string_view message,std::wstring_view url) noexcept;
bool save(std::string_view message,std::span<const std::wstring> urls,std::string_view type,std::string_view bytes) noexcept;
void defer_save(std::string_view message,std::span<const std::wstring> urls,std::string_view type,
                std::string_view prefix,IStream* stream = nullptr) noexcept;
void resume_saves() noexcept;
}
