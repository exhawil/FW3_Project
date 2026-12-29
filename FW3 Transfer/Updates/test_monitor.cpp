// Standalone test. Link monitor.cpp with this stub instead of the publisher.
// Never touches the real deployment directory or the network.
#include "deployment.hpp"
#include <windows.h>
#include <atomic>
#include <fstream>
#include <thread>
#include <stdexcept>
namespace fw3::deploy {
std::atomic<unsigned> calls{};
HANDLE observed;
bool has_key(const fs::path&) {return true;}
Report run(const fs::path&,Action action,const fs::path&) {
    if(action==Action::automatic) {
        ++calls;
        SetEvent(observed);
    }
    return {};
}
}
int main() {
    using namespace fw3::deploy;
    const auto dir=fs::temp_directory_path()/("fw3-watch-"+std::to_string(GetCurrentProcessId()));
    if(!fs::create_directory(dir)) return 1;
    fs::create_directory(dir/L"배포");
    observed=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    watch(dir,true);
    Sleep(300);
    const auto file=dir/L"배포"/L"test.part";
    std::ofstream(file)<<"test";
    if(WaitForSingleObject(observed,950)!=WAIT_TIMEOUT) return 2;
    fs::rename(file,file.parent_path()/L"test.msi");
    if(WaitForSingleObject(observed,3000)!=WAIT_OBJECT_0) return 3;
    if(WaitForSingleObject(observed,2000)!=WAIT_TIMEOUT || calls!=1) return 4;
    watch(dir,false);
    fs::remove_all(dir);
    puts("PASS unrelated file ignored, MSI rename triggered once, no repeat");
}
