#pragma once
#include <cerrno>
#include <string>
#include <sys/stat.h>

// Choose a distinct trash name without overwriting an earlier deleted file.
// Keep the folder prefix and .txt suffix intact for the existing restore flow.
inline std::string unique_deleted_path(const std::string &directory, const std::string &name) {
    const auto dot=name.rfind('.');
    const auto stem=dot==std::string::npos ? name : name.substr(0,dot);
    const auto extension=dot==std::string::npos ? std::string{} : name.substr(dot);
    for(unsigned n=1;n<=10000;++n) {
        const auto path=directory+"/"+(n==1 ? name : stem+" ("+std::to_string(n)+")"+extension);
        struct stat info{};
        if(stat(path.c_str(),&info)!=0) {
            if(errno==ENOENT)return path;
            return {};
        }
    }
    return {};
}
