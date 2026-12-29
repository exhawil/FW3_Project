#pragma once
#include "home/home_hash.hpp"
// Limit task commands to standalone, launchable apps on the FW3 display.
// Nested stacks (home, overview, split-screen) must never be removed as a unit.
void pickerCommand(const S& op,int argc,wchar_t** argv){
    if(!owned()||!booted())fail("Android를 먼저 시작하세요.");
    auto result=device(L"shell \"cmd package query-activities --brief -a android.intent.action.MAIN -c android.intent.category.LAUNCHER; echo :labels; cat /sdcard/Android/data/com.fw3.home/files/labels.tsv 2>/dev/null; echo :tasks; cmd activity stack list | grep -E 'RootTask id=|taskId='\"");
    if(result.code)fail("앱 목록을 읽지 못했습니다.");
    std::map<std::string,std::string> labels;
    struct Task {int id;std::string pkg;};
    std::vector<Task> tasks;
    std::istringstream lines(result.text);
    std::string line;
    int section=0,rootId=-1,children=0;
    Task current{};
    auto finish=[&]{
        if(children==1&&current.id==rootId&&rootId>0&&labels.contains(current.pkg))tasks.push_back(current);
        children=0;current={};rootId=-1;
    };
    while(std::getline(lines,line)){
        while(!line.empty()&&line.back()=='\r')line.pop_back();
        if(line==":labels"){section=1;continue;}
        if(line==":tasks"){section=2;continue;}
        if(!section){
            auto slash=line.find('/'),first=line.find_first_not_of(' ');
            if(slash==line.npos||first>=slash)continue;
            auto pkg=line.substr(first,slash-first);
            if(pkg.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._")==pkg.npos)
                labels[pkg]=pkg;
        }else if(section==1){
            auto tab=line.find('\t');
            auto pkg=line.substr(0,tab);
            if(tab!=line.npos&&labels.contains(pkg)&&line.size()>tab+1)labels[pkg]=line.substr(tab+1);
        }else if(line.starts_with("RootTask id=")){
            finish();
            if(line.find(" displayId=0 userId=0")!=line.npos)
                sscanf_s(line.c_str(),"RootTask id=%d",&rootId);
        }else if(line.find("taskId=")!=line.npos){
            ++children;
            auto start=line.find(": "),end=line.find('/');
            if(start==line.npos||end==line.npos||end<=start+2||line.find(" userId=0 ")==line.npos)continue;
            if(sscanf_s(line.c_str()," taskId=%d",&current.id)==1)current.pkg=line.substr(start+2,end-start-2);
        }
    }
    finish();
    if(op==L"recent"){
        S rows=L"none",ids;
        for(auto& t:tasks){
            rows+=L","+std::to_wstring(t.id)+L":"+S(t.pkg.begin(),t.pkg.end());
            ids+=L" "+std::to_wstring(t.id);
        }
        S channel=std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(GetCurrentProcessId());
        check(device(L"shell \"if dumpsys window | grep mCurrentFocus | grep -q quickstep.RecentsActivity; then input keyevent HOME; fi; "
            L"am start -W -f 0x10008000 -n com.fw3.home/.Picker --es rows "+rows+L" --es channel "+channel+L"\""));
        // Only execute the companion built with this player. Never load an arbitrary
        // replacement APK into the shell process. Previews stay inside Android.
        if(!ids.empty()){
            S script=L"apk=$(pm path com.fw3.home | head -1 | cut -d: -f2); "
                L"if sha256sum $apk | grep -q ^" FW3_HOME_HASH L"; then "
                L"CLASSPATH=$apk app_process /system/bin com.fw3.home.Preview "+channel+ids+L"; fi";
            device(L"shell \""+script+L"\"",0);
        }
    }else if(op==L"catalog"){
        for(auto& [pkg,name]:labels)std::cout<<"0\t"<<pkg<<"\t"<<name<<"\n";
    }else if(op==L"tasks"){
        for(auto& t:tasks)std::cout<<t.id<<"\t"<<t.pkg<<"\t"<<labels[t.pkg]<<"\n";
    }else{
        if(argc!=5)fail("fw3player --help");
        for(auto& t:tasks){
            if(std::to_wstring(t.id)!=argv[3]||S(t.pkg.begin(),t.pkg.end())!=argv[4])continue;
            auto action=S(op==L"close-task"?L"stack remove ":L"task focus ");
            check(device(L"shell cmd activity "+action+std::to_wstring(t.id)));
            if(S(argv[2])==L"--picker")
                check(device(L"shell am broadcast -a com.fw3.home.CLOSED -p com.fw3.home --es task "+std::to_wstring(t.id)));
            return;
        }
        fail("선택한 작업이 변경되었습니다.");
    }
}
