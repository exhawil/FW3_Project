#include "control.hpp"
#include <iostream>
#include <io.h>
#include <cstdio>

int wmain(int argc,wchar_t** argv){
    if(argc==2 && std::wstring_view(argv[1])==L"--help"){
        std::cout<<"fw3nexusctl <operation> <user@host> <port> <identity> <known_hosts> [host-key-name]\n"
                   "Operations: status, system-status, release-list, start, stop, restart, logs, backup, backups,\n"
                   "accounts, sessions, audit, create-account, update-account, reset-password,\n"
                   "revoke-user, drop-session, devices, approve-device, revoke-device,\n"
                   "network, services, configure-services, continuity-configure, stun-configure, turn-configure,\n"
                   "translation-status, translation-configure, translation-manage, log-settings, configure-logs,\n"
                   "verify-backup, restore-backup, initialize.\n"
                   "Remote backup operations: remote-backup-status, remote-backup-connect, remote-backup-create,\n"
                   "remote-backup-list, remote-backup-restore, push-backup-status, push-backup-connect,\n"
                   "push-backup-schedule, push-backup-run, push-backup-list, push-backup-restore.\n"
                   "Stage an archive or switch releases: fw3nexusctl <stage-release|activate-release> <archive|release-id> <user@host> <port> <identity> <known_hosts> [host-key-name]\n"
                   "Upload logo: fw3nexusctl company-logo <image-file> <user@host> <port> <identity> <known_hosts> [host-key-name]\n"
                   "Authenticated operations read {username,password,value} as JSON from stdin.\n";
        return 0;
    }
    if(argc==7 || argc==8){
        const std::wstring_view action=argv[1];
        if(action==L"stage-release" || action==L"activate-release"){
            const nexus::Connection connection{argv[3],argv[4],argv[5],argv[6],argc==8?argv[7]:L""};
            const auto result=action==L"stage-release"?nexus::stage_release(connection,argv[2]):nexus::activate_release(connection,argv[2]);
            (result.exitCode?std::cerr:std::cout)<<nexus::to_utf8(result.text);
            return static_cast<int>(result.exitCode);
        }
    }
    const bool logo=argc>1 && std::wstring_view(argv[1])==L"company-logo";
    const int base=logo?3:2;
    if((argc!=base+4 && argc!=base+5) || !nexus::operation(argv[1])){std::cerr<<"See fw3nexusctl --help\n";return 2;}
    std::string input;
    if(nexus::privileged(argv[1])){
        if(_isatty(_fileno(stdin))){std::cerr<<"Pipe management JSON to stdin.\n";return 2;}
        constexpr size_t limit=16384;
        input.resize(limit+1);
        std::cin.read(input.data(),static_cast<std::streamsize>(input.size()));
        input.resize(static_cast<size_t>(std::cin.gcount()));
        if(std::cin.bad() || (std::cin.fail() && !std::cin.eof()) || input.empty()){
            std::cerr<<"Cannot read management JSON from stdin.\n";return 2;
        }
        if(input.size()>limit){std::cerr<<"Management input exceeds 16 KiB.\n";return 2;}
    }
    const nexus::Connection connection{argv[base],argv[base+1],argv[base+2],argv[base+3],argc==base+5?argv[base+4]:L""};
    const auto result=logo?nexus::upload_logo(connection,argv[2],input):nexus::run(connection,argv[1],input);
    (result.exitCode?std::cerr:std::cout)<<nexus::to_utf8(result.text);
    return static_cast<int>(result.exitCode);
}
