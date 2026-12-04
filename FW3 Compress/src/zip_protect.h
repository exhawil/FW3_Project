#pragma once

namespace zip_aes {
struct Algorithm {
    BCRYPT_ALG_HANDLE handle=nullptr;
    explicit Algorithm(const wchar_t* name,ULONG flags=0) {
        if(BCryptOpenAlgorithmProvider(&handle,name,nullptr,flags)<0)fail("Cannot open Windows crypto provider");
    }
    ~Algorithm(){BCryptCloseAlgorithmProvider(handle,0);}
};
struct Secret {
    vector<unsigned char> bytes;
    explicit Secret(size_t length):bytes(length){}
    ~Secret(){SecureZeroMemory(bytes.data(),bytes.size());}
};

struct Encoder {
    const Algorithm& aes;
    const Algorithm& hmac;
    Secret& password;
    span<const unsigned char> input;
    exception_ptr error;

    static mz_bool emit(void* opaque,mz_zip_archive* zip,mz_uint64 offset,mz_uint64* size,mz_uint32* crc) {
        auto& state=*static_cast<Encoder*>(opaque);
        try {
            *size=state.write(*zip,offset);
            *crc=0; // AE-2 stores only the authentication code.
            return MZ_TRUE;
        }catch(...) {
            state.error=current_exception();
            return MZ_FALSE;
        }
    }

    uint64_t write(mz_zip_archive& zip,uint64_t offset) {
        constexpr ULONG saltBytes=16,keyBytes=32,tagBytes=10,blockBytes=16,chunkBytes=128*1024;
        array<unsigned char,saltBytes> salt{};
        Secret keys(2*keyBytes+2);
        if(BCryptGenRandom(nullptr,salt.data(),saltBytes,BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0 ||
            BCryptDeriveKeyPBKDF2(hmac.handle,password.bytes.data(),static_cast<ULONG>(password.bytes.size()),
                salt.data(),saltBytes,1000,keys.bytes.data(),static_cast<ULONG>(keys.bytes.size()),0)<0)
            fail("Cannot derive ZIP AES keys");
        struct Key {BCRYPT_KEY_HANDLE value=nullptr;~Key(){if(value)BCryptDestroyKey(value);}} cipher;
        struct Auth {BCRYPT_HASH_HANDLE value=nullptr;~Auth(){if(value)BCryptDestroyHash(value);}} auth;
        if(BCryptGenerateSymmetricKey(aes.handle,&cipher.value,nullptr,0,keys.bytes.data(),keyBytes,0)<0 ||
            BCryptCreateHash(hmac.handle,&auth.value,nullptr,0,keys.bytes.data()+keyBytes,keyBytes,0)<0)
            fail("Cannot initialize ZIP AES");
        const auto start=offset;
        auto append=[&](const void* contents,size_t length) {
            if(cancelled())fail("Cancelled");
            if(zip.m_pWrite(zip.m_pIO_opaque,offset,contents,length)!=length)fail("Cannot write encrypted ZIP member");
            offset+=length;
        };
        append(salt.data(),salt.size());
        append(keys.bytes.data()+2*keyBytes,2);
        vector<unsigned char> counters(chunkBytes),ciphertext(chunkBytes);
        uint64_t block=1;
        for(size_t position=0;position<input.size();) {
            if(cancelled())fail("Cancelled");
            const auto n=static_cast<ULONG>(min<size_t>(chunkBytes,input.size()-position));
            const auto work=(n+blockBytes-1)/blockBytes*blockBytes;
            for(ULONG at=0;at<work;at+=blockBytes) {
                // WinZip AES uses a one-based, little-endian block counter.
                memcpy(counters.data()+at,&block,sizeof(block));
                ++block;
            }
            ULONG generated=0;
            if(BCryptEncrypt(cipher.value,counters.data(),work,nullptr,nullptr,0,ciphertext.data(),work,&generated,0)<0 ||
                generated!=work)fail("Cannot encrypt ZIP member");
            for(ULONG i=0;i<n;++i)ciphertext[i]^=input[position+i];
            if(BCryptHashData(auth.value,ciphertext.data(),n,0)<0)fail("Cannot authenticate ZIP member");
            append(ciphertext.data(),n);
            advance(n);
            position+=n;
        }
        array<unsigned char,20> tag{};
        if(BCryptFinishHash(auth.value,tag.data(),static_cast<ULONG>(tag.size()),0)<0)fail("Cannot finish ZIP authentication");
        append(tag.data(),tagBytes);
        return offset-start;
    }
};
}

static void protect_zip(const fs::path& path,bool fromStdin,wstring_view revision) {
    using namespace zip_aes;
    if(!fromStdin && !progress)fail("Use --password-stdin to protect a ZIP from the CLI");
    replace_zip(path,[&](const fs::path&,const Mapping& original,ZipReader& source,mz_zip_archive& zip,ZipOutput&) {
        auto members=editable_members(original,source);
        vector<const ExistingMember*> ordered;
        uint64_t total=0;
        bool hasFile=false;
        for(const auto& [name,member]:members) {
            ordered.push_back(&member);
            if(member.directory)continue;
            hasFile=true;
            mz_zip_archive_file_stat info{};
            if(!mz_zip_reader_file_stat(&source,member.member,&info) || (info.m_method!=0 && info.m_method!=8))
                fail("ZIP protection supports Store and Deflate entries");
            if(info.m_method==0 && info.m_comp_size!=info.m_uncomp_size)fail("Invalid stored member");
            zip_data_offset(original,info);
            if(info.m_comp_size>UINT64_MAX-total)fail("ZIP size overflow");
            total+=info.m_comp_size;
        }
        if(!hasFile)fail("ZIP has no files to protect");
        sort(ordered.begin(),ordered.end(),[](const auto* left,const auto* right){return left->member<right->member;});
        advanced::Password password;
        password.interactive=progress!=nullptr;password.fromStdin=fromStdin;password.setting=true;
        BSTR check=nullptr;
        const auto result=password.get(&check);
        if(check) {
            SecureZeroMemory(check,SysStringByteLen(check));
            SysFreeString(check);
        }
        if(password.aborted)throw advanced::UserCancelled{};
        if(FAILED(result) || !password.text[0])fail("A nonempty UTF-8 password is required");
        const auto chars=static_cast<int>(wcslen(password.text));
        const auto bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,password.text,chars,nullptr,0,nullptr,nullptr);
        if(bytes<=0)fail("Invalid password");
        Secret secret(bytes);
        if(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,password.text,chars,
            reinterpret_cast<char*>(secret.bytes.data()),bytes,nullptr,nullptr)!=bytes)fail("Invalid password");
        SecureZeroMemory(password.text,sizeof(password.text));
        Algorithm aes(BCRYPT_AES_ALGORITHM),hmac(BCRYPT_SHA1_ALGORITHM,BCRYPT_ALG_HANDLE_HMAC_FLAG);
        constexpr wchar_t mode[]=BCRYPT_CHAIN_MODE_ECB;
        if(BCryptSetProperty(aes.handle,BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(mode)),sizeof(mode),0)<0)fail("Cannot configure ZIP AES");
        set_total(total);
        set_phase(OperationPhase::processing);
        for(const auto* member:ordered) {
            if(cancelled())fail("Cancelled");
            if(member->directory) {
                if(!mz_zip_writer_add_from_zip_reader(&zip,&source,member->member))fail("Cannot copy ZIP directory");
                continue;
            }
            mz_zip_archive_file_stat info{};
            if(!mz_zip_reader_file_stat(&source,member->member,&info))fail("Cannot read ZIP member");
            const auto offset=zip_data_offset(original,info);
            Encoder encoder{aes,hmac,secret,{original.data+offset,static_cast<size_t>(info.m_comp_size)}};
            const auto modified=zip_modified(original,source,info);
            ZipTimestamp stamp(modified);
            string extra(stamp.bytes(),stamp.size);
            const unsigned char field[]{0x01,0x99,7,0,2,0,'A','E',3,
                static_cast<unsigned char>(info.m_method),0};
            extra.append(reinterpret_cast<const char*>(field),sizeof(field));
            const auto name=utf8(member->path.generic_wstring());
            if(!fw3_zip_add_encrypted(&zip,name.c_str(),info.m_uncomp_size,info.m_comp_size+28,
                Encoder::emit,&encoder,modified?&stamp.dos:nullptr,extra.data(),static_cast<unsigned>(extra.size()))) {
                if(encoder.error)rethrow_exception(encoder.error);
                fail("Cannot protect ZIP member");
            }
        }
    },revision);
}
