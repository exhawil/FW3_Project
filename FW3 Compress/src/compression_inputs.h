#pragma once

struct CompressionInput {
    fs::path source, relative;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    bool excluded=false;
};

struct CommonInputs {
    size_t git=0,modules=0,temporary=0;
};

static fs::path normalize_compression_input(const fs::path& input) {
    auto path=fs::absolute(input).lexically_normal();
    if(path.filename().empty() && path.has_relative_path())path=path.parent_path();
    return path;
}

static bool output_inside_input(const fs::path& source,const fs::path& parent) {
    auto root=fs::weakly_canonical(source);
    if(root==root.root_path())return volumes::path_starts_with(parent.native(),root.native());
    auto prefix=root.native();
    prefix.push_back(L'\\');
    return volumes::compare_paths(root.native(),parent.native())==0 ||
        volumes::path_starts_with(parent.native(),prefix);
}

static unsigned common_input(const fs::path& path,bool directory) {
    auto name=lower(path.filename().wstring());
    if(directory)return name==L".git"?1:name==L"node_modules"?2:0;
    return name.ends_with(L".tmp")?3:0;
}

static void collect_compression_inputs(const fs::path& root,const fs::path& prefix,
    vector<CompressionInput>& result,CommonInputs& count,bool skipCommon,bool checkCommon=true,bool includeRoot=true) {
    const bool detectCommon=checkCommon && (skipCommon || progress);
    auto add=[&](const fs::path& path,const fs::path& relative,bool emit) {
        if(cancelled())fail("Cancelled");
        CompressionInput item{path,relative};
        if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&item.info))
            throw PathError("Cannot access input",L"입력 항목을 확인할 수 없습니다.",path,GetLastError());
        const auto attr=item.info.dwFileAttributes;
        const bool directory=(attr&FILE_ATTRIBUTE_DIRECTORY)!=0;
        const auto kind=detectCommon?common_input(path,directory):0;
        if(kind==1)++count.git;
        if(kind==2)++count.modules;
        if(kind==3)++count.temporary;
        item.excluded=kind!=0;
        const bool special=(attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE))!=0;
        if(special && !item.excluded)
            throw PathError("Unsupported input",L"링크 또는 특수 장치는 압축할 수 없습니다.",path);
        if(emit && !(skipCommon && item.excluded))result.push_back(move(item));
        return directory && !special && !kind;
    };
    if(!add(root,prefix,includeRoot)) {
        if(!includeRoot)fail("Deferred compression folder changed while waiting for the exclusion choice");
        return;
    }
    for(auto it=fs::recursive_directory_iterator(root);it!=fs::recursive_directory_iterator();++it) {
        if(!add(it->path(),prefix/it->path().lexically_relative(root),true))it.disable_recursion_pending();
    }
}

static void filter_compression_inputs(vector<CompressionInput>& inputs,const CommonInputs& count,bool exclude) {
    if(!exclude && progress && (count.git || count.modules || count.temporary)) {
        auto message=L".git 폴더 "+to_wstring(count.git)+L"개\r\nnode_modules 폴더 "+to_wstring(count.modules)+
            L"개\r\n*.tmp 파일 "+to_wstring(count.temporary)+L"개";
        ConflictDialog options{message.c_str()};
        const auto result=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(201),nullptr,
            commonInputsDialog,reinterpret_cast<LPARAM>(&options));
        if(result==-1)fail("Cannot display exclusion dialog");
        if(result!=IDYES && result!=IDNO) {
            InterlockedExchange(&progress->cancelled,1);
            fail("Cancelled");
        }
        exclude=result==IDYES;
    }
    if(exclude)erase_if(inputs,[](const CompressionInput& item){return item.excluded;});
    if(inputs.empty())fail("No input remains after exclusions");
    vector<pair<fs::path,fs::path>> deferred;
    for(const auto& input:inputs) {
        if(input.info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE))
            throw PathError("Unsupported input",L"링크 또는 특수 장치는 압축할 수 없습니다.",input.source);
        if(input.excluded && (input.info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))
            deferred.emplace_back(input.source,input.relative);
    }
    CommonInputs unused;
    for(const auto& [path,relative]:deferred)
        collect_compression_inputs(path,relative,inputs,unused,false,false,false);
}
