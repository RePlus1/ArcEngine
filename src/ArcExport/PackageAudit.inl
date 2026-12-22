namespace Arc::Export {
bool validateWindowsPackage(const std::filesystem::path& directory,std::string& error) {
    try {
        const auto check=[](bool condition,const std::string& text){if(!condition)throw std::runtime_error(text);};
        const auto root=Core::nativeFilePath(std::filesystem::canonical(directory));
        check(!std::filesystem::is_symlink(std::filesystem::symlink_status(directory)),"Package root cannot be a symbolic link");
        const auto manifest=readJson(root/"export-manifest.json",32*1024*1024);
        check(manifest.at("formatVersion")==1 && manifest.at("engineVersion").get<std::string>()==Core::version() && manifest.at("configuration")=="Release","Package version or configuration mismatch");
        const auto& files=manifest.at("files");check(files.is_array() && files.size()<=100000,"Invalid package file list");
        std::set<std::string> names;std::uintmax_t bytes=0;
        for(const auto& file:files) {
            const auto relative=Core::pathFromUtf8(file.at("path").get<std::string>());
            check(safeRelative(relative),"Unsafe package path");const auto name=lower(utf8(relative));
            check(names.insert(name).second,"Duplicate package path");
            check(!name.starts_with("qt6") && !name.starts_with("arceditor") && !name.ends_with(".pdb") && !debugDll(lower(utf8(relative.filename()))),"Development-only file in game package");
            const auto path=Core::nativeFilePath(root/relative);
            check(within(root,Core::nativeFilePath(std::filesystem::canonical(path))),"Package path escapes its root");
            std::size_t depth=0;
            for(auto ancestor=path;ancestor!=root;ancestor=ancestor.parent_path()) {
                check(++depth<=128 && ancestor.parent_path()!=ancestor,"Package ancestor bound exceeded");
                check(!std::filesystem::is_symlink(std::filesystem::symlink_status(ancestor)),"Package entry cannot traverse a symbolic link");
            }
            check(std::filesystem::file_size(path)==file.at("bytes").get<std::uintmax_t>(),"Package file size mismatch: "+name);
            const auto hash=Assets::AssetCache::hashFile(path,&error);check(hash && *hash==file.at("sha256").get<std::string>(),"Package file hash mismatch: "+name);
            bytes+=file.at("bytes").get<std::uintmax_t>();check(bytes<=8ULL*1024*1024*1024,"Package size budget exceeded");
        }
        for(auto required:{"arcplayer.exe","arcplayer.runtime.json","game.runtime.json","project/game.arcproj"})check(names.contains(required),"Required runtime file missing");
        for(const auto& file:files) {
            const auto relative=Core::pathFromUtf8(file.at("path").get<std::string>());
            const auto extension=lower(utf8(relative.extension()));if(extension!=".exe" && extension!=".dll")continue;
            std::vector<std::string> imports;check(readPeImports(Core::nativeFilePath(root/relative),imports,error),"Invalid packaged PE binary");
            for(auto name:imports){name=lower(name);check(systemDll(name)||names.contains(name),"Packaged binary dependency missing: "+name);}
        }
        std::size_t visited=0;
        for(const auto& entry:std::filesystem::recursive_directory_iterator(root)) {
            check(++visited<=200000,"Package entry count exceeds audit bound");
            check(!entry.is_symlink(),"Package contains a symbolic link");
            if(!entry.is_regular_file())continue;
            const auto name=lower(utf8(entry.path().lexically_relative(root)));
            if(name=="export-manifest.json" || name.starts_with("logs/") || name.starts_with("project/.arc/"))continue;
            check(names.contains(name),"Unmanifested package file: "+name);
        }
        const auto runtime=readJson(root/"game.runtime.json",4096);
        check(runtime.at("formatVersion")==1 && lower(runtime.at("project").get<std::string>())=="project/game.arcproj","Runtime project path is not portable");
        const auto project=Project::ProjectSerializer::load(Core::nativeFilePath(root/Core::pathFromUtf8(runtime.at("project").get<std::string>())));
        check(static_cast<bool>(project),"Packaged project is invalid");
        error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
}
