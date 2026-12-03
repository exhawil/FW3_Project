#include "file_watch.hpp"
#include <utility>

namespace fw3::text {

FileWatch::FileWatch(FileWatch&& other) noexcept { *this = std::move(other); }

FileWatch& FileWatch::operator=(FileWatch&& other) noexcept {
    if (this == &other) return *this;
    if (signal_ != INVALID_HANDLE_VALUE) FindCloseChangeNotification(signal_);
    signal_ = std::exchange(other.signal_, INVALID_HANDLE_VALUE);
    file_ = std::move(other.file_);
    attributes_ = other.attributes_;
    existed_ = other.existed_;
    return *this;
}

FileWatch::~FileWatch() {
    if (signal_ != INVALID_HANDLE_VALUE) FindCloseChangeNotification(signal_);
}

void FileWatch::start(const std::filesystem::path& file) {
    file_ = file;
    signal_ = FindFirstChangeNotificationW(file.parent_path().c_str(), FALSE,
        FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_CREATION);
    existed_ = GetFileAttributesExW(file_.c_str(), GetFileExInfoStandard, &attributes_) != FALSE;
}

bool FileWatch::changed() noexcept {
    if (signal_ == INVALID_HANDLE_VALUE || WaitForSingleObject(signal_, 0) != WAIT_OBJECT_0) return false;
    if (!FindNextChangeNotification(signal_)) {
        FindCloseChangeNotification(signal_);
        signal_ = INVALID_HANDLE_VALUE;
    }
    WIN32_FILE_ATTRIBUTE_DATA current{};
    const bool exists = GetFileAttributesExW(file_.c_str(), GetFileExInfoStandard, &current) != FALSE;
    const bool differs = exists != existed_ || (exists &&
        (CompareFileTime(&current.ftLastWriteTime, &attributes_.ftLastWriteTime) != 0 ||
         CompareFileTime(&current.ftCreationTime, &attributes_.ftCreationTime) != 0 ||
         current.nFileSizeHigh != attributes_.nFileSizeHigh || current.nFileSizeLow != attributes_.nFileSizeLow));
    existed_ = exists;
    attributes_ = current;
    return differs;
}

} // namespace fw3::text
