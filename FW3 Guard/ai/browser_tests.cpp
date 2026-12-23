#include <windows.h>
#include "browser.hpp"
#include <iostream>
#include <sstream>
#include <iomanip>
#include <array>
#include <source_location>
#include <fstream>
namespace fs=std::filesystem;
void require(bool condition,std::source_location loc=std::source_location::current()) {
    if (!condition) throw std::runtime_error("failure at line "+std::to_string(loc.line()));
}
std::string row(int id, bool ad) {
    std::array<int,32> x{};
    x[1]=255; x[2]=75; x[3]=62; x[4]=31;
    x[20]=ad?255:0; // synthetic floating slot vs otherwise identical inline content
    x[26]=id%251; x[27]=id*13%253; x[28]=id*5%211;
    std::ostringstream out;
    out<<std::hex<<std::setfill('0')<<std::setw(64)<<id<<':';
    for (auto v:x) out<<std::setw(2)<<v;
    return out.str();
}
int main() try {
    auto path=fs::temp_directory_path()/("fw3-browser-"+std::to_string(GetCurrentProcessId())+".sqlite");
    require(!fs::exists(path));
    struct Cleanup { fs::path path; ~Cleanup(){std::error_code ec;fs::remove(path,ec);} } cleanup{path};
    auto run=[&](std::string command){return browser::dispatch(path,command);};
    require(run("status").find("\"total\":0")!=std::string::npos);
    bool rejected=false;
    try {run("ad invalid");} catch (...) {rejected=true;}
    require(rejected);
    run("ad "+row(1,true));
    require(run("ad "+row(1,true)).find("\"pending\":1")!=std::string::npos);
    require(run("scan "+row(1,true)).find(",1]")!=std::string::npos);
    require(run("train").find("more_data")!=std::string::npos);
    for (int i=2;i<=240;++i) run((i%2?"ad ":"normal ")+row(i,i%2!=0));
    auto baseline=run("scan "+row(333,true)+" "+row(334,false));
    auto result=run("idle");
    if (result.find("accepted")==std::string::npos) {
        require(result.find("\"pending\":240")!=std::string::npos);
        std::cout<<"PC busy, verified deferral and starting manual validation\n";
        result=run("train");
    } else std::cout<<"Idle validation accepted\n";
    auto learned=run("scan "+row(333,true)+" "+row(334,false));
    std::cout<<baseline<<"\n"<<result<<"\n"<<learned<<"\n";
    require(result.find("accepted")!=std::string::npos && baseline!=learned);
    require(run("train").find("retained")!=std::string::npos);
    require(learned==run("scan "+row(333,true)+" "+row(334,false)));
    require(run("normal "+row(1,true)).find("\"personal\":0")!=std::string::npos);
    require(run("scan "+row(1,true)).find(",2]")!=std::string::npos);
    require(run("reset "+row(1,true)).find("\"total\":239")!=std::string::npos);
    require(run("scan "+row(1,true)).find(",0]")!=std::string::npos);
    require(run("labels 0").find("\"items\":[{")!=std::string::npos);
    require(run("labels 30").find("\"items\":[]")!=std::string::npos);
    require(run("forget "+row(2,true).substr(0,64)).find("\"total\":238")!=std::string::npos);
    for (auto bad:{"forget test","labels -1","labels 1x","clear-labels"}) {
        bool rejected=false;
        try {run(bad);} catch (const std::exception&) {rejected=true;}
        require(rejected);
    }
    require(run("clear-labels confirm").find("\"pending\":0")!=std::string::npos);
    require(run("labels 0").find("\"total\":0")!=std::string::npos);
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
