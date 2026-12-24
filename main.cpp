#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <regex>
#include <filesystem>
#include <stdexcept>
#include <cstdlib>
#include <chrono>

namespace fs = std::filesystem;

namespace color {
    inline constexpr const char* reset = "\033[0m";
    inline constexpr const char* tag   = "\033[36m"; // cyan lembut untuk [SMITH]
    inline constexpr const char* ok    = "\033[32m"; // hijau lembut untuk status selesai
    inline constexpr const char* dim   = "\033[90m"; // abu-abu redup untuk detail path/label
    inline constexpr const char* err   = "\033[31m"; // merah lembut untuk error
}

struct PackageMeta {
    std::string pacname;
    std::string version;
    std::string author;
};

static std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

static std::string stripQuotes(const std::string& s) {
    std::string v = trim(s);
    if (v.size() >= 2 &&
        ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\''))) {
        return v.substr(1, v.size() - 2);
    }
    return v;
}

static std::string shellsQuote(const std::string& s) {
    std::string quoted = "'";
    for (char c : s) {
        if (c == '\'') {
            quoted += "'\\''";
        } else {
            quoted += c;
        }
    }
    quoted += "'";
    return quoted;
}

static std::string getEnvOrDefault(const char* name, const std::string& fallback = "") {
    const char* val = std::getenv(name);
    if (val && *val != '\0') return std::string(val);
    return fallback;
}

static std::string readFile(const fs::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Cannot open file: " + path.string());
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

static void writeFile(const fs::path& path, const std::string& content) {
    std::ofstream file(path);
    if (!file) {
        throw std::runtime_error("Cannot write file: " + path.string());
    }
    file << content;
}

static std::string loadLibPath(const fs::path& configPath = "config.crof") {
    if (!fs::exists(configPath)) {
        return "";
    }

    std::string content = readFile(configPath);
    std::regex libRegex(R"REGEX(libpath\s*=\s*"([^"]+)")REGEX");
    std::smatch match;

    if (std::regex_search(content, match, libRegex)) {
        std::string libPath = match[1].str();
        if (!libPath.empty() && libPath.back() != '/') {
            libPath += '/';
        }
        return libPath;
    }
    return "";
}

static PackageMeta parseMetaCrof(const fs::path& metaPath) {
    if (!fs::exists(metaPath)) {
        throw std::runtime_error("meta.crof not found at: " + metaPath.string());
    }

    PackageMeta meta;
    std::istringstream iss(readFile(metaPath));
    std::string line;

    while (std::getline(iss, line)) {
        // Abaikan komentar opsional (# atau //)
        size_t commentPos = line.find('#');
        if (commentPos != std::string::npos) line = line.substr(0, commentPos);
        size_t slashPos = line.find("//");
        if (slashPos != std::string::npos) line = line.substr(0, slashPos);

        line = trim(line);
        if (line.empty()) continue;

        size_t eqPos = line.find('=');
        if (eqPos == std::string::npos) continue;

        std::string key = trim(line.substr(0, eqPos));
        std::string val = stripQuotes(line.substr(eqPos + 1));

        if (key == "pacname") meta.pacname = val;
        else if (key == "version") meta.version = val;
        else if (key == "author") meta.author = val;
    }

    if (meta.pacname.empty()) {
        throw std::runtime_error("Invalid meta.crof: missing 'pacname'");
    }
    if (meta.version.empty()) meta.version = "0.0.0";
    if (meta.author.empty()) meta.author = "unknown";

    return meta;
}

static void printMeta(const PackageMeta& meta) {
    std::cout << color::dim << "  Package : " << color::reset << meta.pacname << "\n";
    std::cout << color::dim << "  Version : " << color::reset << meta.version << "\n";
    std::cout << color::dim << "  Author  : " << color::reset << meta.author << "\n";
}

static fs::path makeTempCloneDir(const std::string& prefix = "smith_fetch_") {
    auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path tmpDir = fs::temp_directory_path() / (prefix + std::to_string(ticks));
    fs::create_directories(tmpDir);
    return tmpDir;
}

static void cloneRepo(const std::string& repoUrl, const fs::path& destDir) {
    std::string cmd = "git clone --depth 1 " + shellsQuote(repoUrl) + " " + shellsQuote(destDir.string());
    int status = std::system(cmd.c_str());
    if (status != 0) {
        throw std::runtime_error("Failed to clone repository via git: " + repoUrl);
    }
}

static void pullRepo(const fs::path& repoDir) {
    std::string cmd = "git -C " + shellsQuote(repoDir.string()) + " pull --ff-only";
    int status = std::system(cmd.c_str());
    if (status != 0) {
        throw std::runtime_error("Failed to update repository via git pull: " + repoDir.string());
    }
}

static void copyLibraryToLibPath(const fs::path& srcDir, const fs::path& targetPkgDir, bool keepGitDir = false) {
    if (fs::exists(targetPkgDir)) {
        fs::remove_all(targetPkgDir);
    }
    fs::create_directories(targetPkgDir);

    for (const auto& entry : fs::recursive_directory_iterator(srcDir)) {
        fs::path rel = fs::relative(entry.path(), srcDir);
        if (!keepGitDir) {
            bool isGitEntry = false;
            for (const auto& part : rel) {
                if (part == ".git") {
                    isGitEntry = true;
                    break;
                }
            }
            if (isGitEntry) continue;
        }

        fs::path outPath = targetPkgDir / rel;
        if (entry.is_directory()) {
            fs::create_directories(outPath);
        } else if (entry.is_regular_file()) {
            fs::copy_file(entry.path(), outPath, fs::copy_options::overwrite_existing);
        }
    }
}

static void cmdGetCompiler(const std::string& customRepoUrl = "") {
    const std::string defaultRepo = "https://github.com/Ad1tyzzRamadhani/quelang.git";
    std::string repoUrl = customRepoUrl.empty()
        ? getEnvOrDefault("QUELANG_REPO_URL", defaultRepo)
        : customRepoUrl;

    std::string cxxBin = getEnvOrDefault("CXX", "g++");
    std::string prefix = getEnvOrDefault("PREFIX");
    fs::path binDir = !prefix.empty() ? (fs::path(prefix) / "bin") : fs::path("/usr/local/bin");

    fs::path cwd = fs::current_path();
    fs::path buildDir;
    bool inCompilerSourceDir = fs::exists(cwd / "main.cpp");

    if (inCompilerSourceDir) {
        buildDir = cwd;
        std::cout << color::tag << "[SMITH] " << color::reset
                  << "Detected main.cpp in current directory, building in-place...\n";
    } else {
        std::string defaultWorkDir = (cwd / "quelang").string();
        buildDir = fs::path(getEnvOrDefault("WORK_DIR", defaultWorkDir));

        if (fs::exists(buildDir / ".git")) {
            std::cout << color::tag << "[SMITH] " << color::reset
                      << "Updating compiler source in " << color::dim << buildDir.string() << color::reset << "...\n";
            pullRepo(buildDir);
        } else {
            std::cout << color::tag << "[SMITH] " << color::reset
                      << "Fetching compiler from " << repoUrl << "...\n";
            cloneRepo(repoUrl, buildDir);
        }
    }

    fs::path mainCpp = buildDir / "main.cpp";
    if (!fs::exists(mainCpp)) {
        throw std::runtime_error("main.cpp not found in: " + buildDir.string());
    }

    fs::path qcOut = buildDir / "qc";
    std::cout << color::tag << "[SMITH] " << color::reset
              << "Compiling compiler (" << cxxBin << " -std=c++17 -O2 main.cpp -o qc)...\n";

    std::string compileCmd = "cd " + shellsQuote(buildDir.string()) + " && " +
                             shellsQuote(cxxBin) + " -std=c++17 -O2 main.cpp -o qc";
    if (std::system(compileCmd.c_str()) != 0 || !fs::exists(qcOut)) {
        throw std::runtime_error("Failed to compile Quelang compiler (qc)");
    }

    fs::create_directories(binDir);
    fs::path targetBin = binDir / "qc";

    std::string installCmd = "chmod +x " + shellsQuote(qcOut.string()) + " && mv " +
                             shellsQuote(qcOut.string()) + " " + shellsQuote(targetBin.string());
    if (std::system(installCmd.c_str()) != 0) {
        throw std::runtime_error("Failed to install qc to " + targetBin.string());
    }

    std::cout << color::tag << "[SMITH] " << color::ok << "qc terpasang di "
              << color::reset << targetBin.string() << "\n";
}

static void cmdMakeProject(const std::string& projectName) {
    fs::path projectDir(projectName);
    if (fs::exists(projectDir)) {
        throw std::runtime_error("Target already exists: " + projectDir.string());
    }

    fs::create_directories(projectDir / "src");
    writeFile(projectDir / "config.crof", "libpath = \"src\"\n");
    writeFile(projectDir / "main.q", "int main() { return 0; }\n");

    std::cout << color::tag << "[SMITH] " << color::ok << "Created project "
              << color::reset << projectDir.string() << "\n";
    std::cout << color::dim << "  - config.crof (libpath = \"src\")\n"
              << "  - src/\n"
              << "  - main.q" << color::reset << "\n";
}

static void cmdInspect(const std::string& source) {
    fs::path localPath(source);
    if (fs::exists(localPath)) {
        fs::path metaPath = fs::is_directory(localPath) ? (localPath / "meta.crof") : localPath;
        PackageMeta meta = parseMetaCrof(metaPath);
        printMeta(meta);
        return;
    }

    fs::path tmpDir = makeTempCloneDir();
    try {
        cloneRepo(source, tmpDir);
        PackageMeta meta = parseMetaCrof(tmpDir / "meta.crof");
        printMeta(meta);
        fs::remove_all(tmpDir);
    } catch (...) {
        fs::remove_all(tmpDir);
        throw;
    }
}

static void cmdInstall(const std::string& source) {
    std::string libPath = loadLibPath("config.crof");
    if (libPath.empty()) {
        throw std::runtime_error("libpath not found in config.crof");
    }

    fs::path localPath(source);
    if (fs::exists(localPath) && fs::is_directory(localPath)) {
        PackageMeta meta = parseMetaCrof(localPath / "meta.crof");
        std::cout << color::tag << "[SMITH] " << color::reset << "Checking metadata...\n";
        printMeta(meta);

        fs::path destDir = fs::path(libPath) / meta.pacname;
        copyLibraryToLibPath(localPath, destDir, false);
        std::cout << color::tag << "[SMITH] " << color::ok << "Installed '" << meta.pacname
                  << "' (" << meta.version << ") -> " << color::dim << destDir.string() << color::reset << "\n";
        return;
    }

    fs::path tmpDir = makeTempCloneDir();
    try {
        std::cout << color::tag << "[SMITH] " << color::reset << "Cloning via git: " << source << "\n";
        cloneRepo(source, tmpDir);

        PackageMeta meta = parseMetaCrof(tmpDir / "meta.crof");
        std::cout << color::tag << "[SMITH] " << color::reset << "Metadata verified:\n";
        printMeta(meta);

        fs::path destDir = fs::path(libPath) / meta.pacname;
        copyLibraryToLibPath(tmpDir, destDir, false);
        std::cout << color::tag << "[SMITH] " << color::ok << "Pushed to libpath: "
                  << color::dim << destDir.string() << color::reset << "\n";

        fs::remove_all(tmpDir);
    } catch (...) {
        fs::remove_all(tmpDir);
        throw;
    }
}

static void cmdList() {
    std::string libPath = loadLibPath("config.crof");
    if (libPath.empty()) {
        throw std::runtime_error("libpath not found in config.crof");
    }

    fs::path libRoot(libPath);
    if (!fs::exists(libRoot)) {
        std::cout << color::tag << "[SMITH] " << color::reset << "libpath directory does not exist: " << libRoot.string() << "\n";
        return;
    }

    std::cout << color::tag << "[SMITH] " << color::reset << "Packages in " << color::dim << libRoot.string() << color::reset << ":\n";
    for (const auto& entry : fs::directory_iterator(libRoot)) {
        if (!entry.is_directory()) continue;
        fs::path metaFile = entry.path() / "meta.crof";
        if (fs::exists(metaFile)) {
            PackageMeta meta = parseMetaCrof(metaFile);
            std::cout << "  - " << meta.pacname << " " << color::ok << "v" << meta.version
                      << color::dim << " (by " << meta.author << ")" << color::reset << "\n";
        }
    }
}

static fs::path resolveInstalledPkgDir(const std::string& pkgName) {
    std::string libPath = loadLibPath("config.crof");
    if (libPath.empty()) {
        throw std::runtime_error("libpath not found in config.crof");
    }
    fs::path pkgDir = fs::path(libPath) / pkgName;
    if (!fs::exists(pkgDir) || !fs::is_directory(pkgDir)) {
        throw std::runtime_error("Package not found in libpath: " + pkgName);
    }
    return pkgDir;
}

static void cmdVersion(const std::string& pkgName) {
    fs::path pkgDir = resolveInstalledPkgDir(pkgName);
    PackageMeta meta = parseMetaCrof(pkgDir / "meta.crof");
    std::cout << meta.version << "\n";
}

static void cmdDrop(const std::string& pkgName) {
    fs::path pkgDir = resolveInstalledPkgDir(pkgName);
    PackageMeta meta = parseMetaCrof(pkgDir / "meta.crof");
    fs::remove_all(pkgDir);
    std::cout << color::tag << "[SMITH] " << color::ok << "Dropped package '" << meta.pacname
              << "' " << color::dim << "(" << pkgDir.string() << ")" << color::reset << "\n";
}

static void cmdInfo(const std::string& target) {
    std::string libPath = loadLibPath("config.crof");
    if (!libPath.empty()) {
        fs::path installedMeta = fs::path(libPath) / target / "meta.crof";
        if (fs::exists(installedMeta)) {
            PackageMeta meta = parseMetaCrof(installedMeta);
            printMeta(meta);
            return;
        }
    }
    // Jika bukan nama paket di libpath, perlakukan sebagai direktori lokal atau repo git
    cmdInspect(target);
}

static void printUsage() {
    std::cout << color::tag << "Usage:\n" << color::reset
              << "  smith make app <projectname>     Create project dir with config.crof, src/, and main.q\n"
              << "  smith make <projectname>         Shorthand for 'smith make app <projectname>'\n"
              << "  smith get compiler [repo_url]    Install or update the Quelang compiler (qc)\n"
              << "  smith install <git_url_or_dir>   Clone via git, read meta.crof, and push to libpath\n"
              << "  smith inspect <git_url_or_dir>   Check pacname, version, and author from meta.crof\n"
              << "  smith info <package_or_source>   Show metadata from meta.crof\n"
              << "  smith version <package_name>     Show installed package version\n"
              << "  smith drop <package_name>        Remove installed package from libpath\n"
              << "  smith list                       List installed packages with meta.crof in libpath\n";
}

int main(int argc, char* argv[]) {
    try {
        if (argc < 2) {
            printUsage();
            return 1;
        }

        std::string cmd = argv[1];
        if (cmd == "get") {
            if (argc < 3) {
                throw std::runtime_error("Missing target after 'get' (try: smith get compiler)");
            }
            std::string target = argv[2];
            if (target == "compiler" || target == "qc") {
                std::string repoOverride = (argc >= 4) ? argv[3] : "";
                cmdGetCompiler(repoOverride);
            } else {
                throw std::runtime_error("Unknown 'get' target: " + target);
            }
        } else if (cmd == "make") {
            if (argc < 3) {
                throw std::runtime_error("Missing project name");
            }
            std::string sub = argv[2];
            if (sub == "app" || sub == "proj" || sub == "project") {
                if (argc < 4) {
                    throw std::runtime_error("Missing project name after 'make " + sub + "'");
                }
                cmdMakeProject(argv[3]);
            } else {
                cmdMakeProject(sub);
            }
        } else if (cmd == "install" || cmd == "add" || cmd == "push") {
            if (argc < 3) {
                throw std::runtime_error("Missing repository URL or directory path");
            }
            cmdInstall(argv[2]);
        } else if (cmd == "inspect" || cmd == "info" || cmd == "check") {
            if (argc < 3) {
                throw std::runtime_error("Missing repository URL or directory path");
            }
            if (cmd == "info") {
                cmdInfo(argv[2]);
            } else {
                cmdInspect(argv[2]);
            }
        } else if (cmd == "version") {
            if (argc < 3) {
                throw std::runtime_error("Missing package name");
            }
            cmdVersion(argv[2]);
        } else if (cmd == "drop") {
            if (argc < 3) {
                throw std::runtime_error("Missing package name");
            }
            cmdDrop(argv[2]);
        } else if (cmd == "list" || cmd == "ls") {
            cmdList();
        } else {
            printUsage();
            return 1;
        }
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << color::err << "[SMITH][ERROR] " << color::reset << ex.what() << "\n";
        return 1;
    }
}
