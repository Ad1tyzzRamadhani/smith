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
    inline constexpr const char* brand = "\033[38;5;110m"; // biru keabu-abuan lembut
    inline constexpr const char* accent= "\033[38;5;151m"; // hijau sage lembut
    inline constexpr const char* warn  = "\033[38;5;222m"; // kuning pastel lembut
    inline constexpr const char* dim   = "\033[38;5;245m"; // abu-abu netral
    inline constexpr const char* err   = "\033[38;5;210m"; // merah coral lembut
}

struct PackageMeta {
    std::string pacname;
    std::string version;
    std::string author;
    std::string srcurl;
};

static void logInfo(const std::string& msg) {
    std::cout << color::brand << "[smith]" << color::reset << " " << msg << "\n";
}

static void logStep(const std::string& msg) {
    std::cout << color::dim << "  · " << color::reset << msg << "\n";
}

static void logOk(const std::string& msg) {
    std::cout << color::accent << "  ✓ " << color::reset << msg << "\n";
}

static void logWarn(const std::string& msg) {
    std::cout << color::warn << "  ! " << color::reset << msg << "\n";
}

static std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

static std::string toLower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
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

static fs::path resolveBinDir() {
    std::string prefix = getEnvOrDefault("PREFIX");
    if (!prefix.empty()) {
        return fs::path(prefix) / "bin";
    }
    return fs::path("/usr/local/bin");
}

static std::string findBinaryInPath(const std::string& binName) {
    std::string pathEnv = getEnvOrDefault("PATH");
    if (pathEnv.empty()) return "";

    size_t start = 0;
    while (start <= pathEnv.size()) {
        size_t pos = pathEnv.find(':', start);
        std::string dirStr = (pos == std::string::npos)
            ? pathEnv.substr(start)
            : pathEnv.substr(start, pos - start);

        if (!dirStr.empty()) {
            std::error_code ec;
            fs::path candidate = fs::path(dirStr) / binName;
            if (fs::exists(candidate, ec) && fs::is_regular_file(candidate, ec)) {
                auto perms = fs::status(candidate, ec).permissions();
                bool isExec = ((perms & fs::perms::owner_exec) != fs::perms::none) ||
                              ((perms & fs::perms::group_exec) != fs::perms::none) ||
                              ((perms & fs::perms::others_exec) != fs::perms::none);
                if (isExec) {
                    return fs::weakly_canonical(candidate, ec).string();
                }
            }
        }

        if (pos == std::string::npos) break;
        start = pos + 1;
    }

    return "";
}

static void printBinaryStatus(const std::string& binName, const fs::path& fallbackBinDir) {
    std::string inPath = findBinaryInPath(binName);
    if (!inPath.empty()) {
        std::cout << color::accent << "  ✓ " << color::reset << binName
                  << color::dim << "  -> " << color::reset << inPath << "\n";
        return;
    }

    std::error_code ec;
    fs::path inPrefix = fallbackBinDir / binName;
    if (fs::exists(inPrefix, ec) && fs::is_regular_file(inPrefix, ec)) {
        std::cout << color::warn << "  ! " << color::reset << binName
                  << color::dim << "  ada di " << inPrefix.string()
                  << " (belum terdeteksi di PATH)" << color::reset << "\n";
    } else {
        std::cout << color::err << "  ✗ " << color::reset << binName
                  << color::dim << "  tidak ditemukan di PATH" << color::reset << "\n";
    }
}

static void cmdStatus() {
    fs::path binDir = resolveBinDir();
    logInfo("Status binary toolchain");
    printBinaryStatus("qc", binDir);
    printBinaryStatus("cru", binDir);
    printBinaryStatus("smith", binDir);
}

static std::string readFile(const fs::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Gagal membuka file: " + path.string());
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

static void writeFile(const fs::path& path, const std::string& content) {
    std::ofstream file(path);
    if (!file) {
        throw std::runtime_error("Gagal menulis file: " + path.string());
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
        throw std::runtime_error("meta.crof tidak ditemukan di: " + metaPath.string());
    }

    PackageMeta meta;
    std::istringstream iss(readFile(metaPath));
    std::string line;

    while (std::getline(iss, line)) {
        std::string cleaned;
        cleaned.reserve(line.size());
        bool inDouble = false;
        bool inSingle = false;

        for (size_t i = 0; i < line.size(); ++i) {
            char c = line[i];
            if (c == '"' && !inSingle) {
                inDouble = !inDouble;
                cleaned.push_back(c);
            } else if (c == '\'' && !inDouble) {
                inSingle = !inSingle;
                cleaned.push_back(c);
            } else if (!inDouble && !inSingle && c == '#') {
                break;
            } else if (!inDouble && !inSingle && c == '/' && i + 1 < line.size() && line[i + 1] == '/') {
                break;
            } else {
                cleaned.push_back(c);
            }
        }

        line = trim(cleaned);
        if (line.empty()) continue;

        size_t eqPos = line.find('=');
        if (eqPos == std::string::npos) continue;

        std::string key = trim(line.substr(0, eqPos));
        std::string val = stripQuotes(line.substr(eqPos + 1));

        if (key == "pacname") meta.pacname = val;
        else if (key == "version") meta.version = val;
        else if (key == "author") meta.author = val;
        else if (key == "srcurl") meta.srcurl = val;
    }

    if (meta.pacname.empty()) {
        throw std::runtime_error("meta.crof tidak valid: 'pacname' kosong.");
    }
    if (meta.version.empty()) meta.version = "0.0.0";
    if (meta.author.empty()) meta.author = "unknown";

    return meta;
}

static void printMeta(const PackageMeta& meta) {
    std::cout << color::dim << "  paket   : " << color::reset << meta.pacname << "\n";
    std::cout << color::dim << "  versi   : " << color::reset << meta.version << "\n";
    std::cout << color::dim << "  author  : " << color::reset << meta.author << "\n";
    if (!meta.srcurl.empty()) {
        std::cout << color::dim << "  srcurl  : " << color::reset << meta.srcurl << "\n";
    }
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
        throw std::runtime_error("Gagal mengunduh repository: " + repoUrl);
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

static void buildAndInstallComponent(
    const std::string& label,
    const std::string& repoUrl,
    const fs::path& sourceDir,
    const std::string& binaryName,
    const fs::path& binDir,
    const std::string& cxxBin
) {
    logInfo("Memproses " + label + "...");

    if (fs::exists(sourceDir)) {
        fs::remove_all(sourceDir);
    }
    logStep("Mengunduh dari " + repoUrl);
    cloneRepo(repoUrl, sourceDir);

    fs::path mainCpp = sourceDir / "main.cpp";
    if (!fs::exists(mainCpp)) {
        throw std::runtime_error("main.cpp tidak ditemukan pada " + label + ": " + sourceDir.string());
    }

    fs::path builtBin = sourceDir / binaryName;
    logStep("Mengompilasi " + binaryName + " (" + cxxBin + " -std=c++17 -O2)...");
    std::string compileCmd = "cd " + shellsQuote(sourceDir.string()) + " && " +
                             shellsQuote(cxxBin) + " -std=c++17 -O2 main.cpp -o " + shellsQuote(binaryName);
    if (std::system(compileCmd.c_str()) != 0 || !fs::exists(builtBin)) {
        throw std::runtime_error("Kompilasi " + binaryName + " gagal.");
    }

    fs::create_directories(binDir);
    fs::path targetBin = binDir / binaryName;
    std::string installCmd = "chmod +x " + shellsQuote(builtBin.string()) + " && mv " +
                             shellsQuote(builtBin.string()) + " " + shellsQuote(targetBin.string());
    if (std::system(installCmd.c_str()) != 0) {
        throw std::runtime_error("Gagal memindahkan " + binaryName + " ke " + targetBin.string());
    }

    std::error_code ec;
    fs::remove_all(sourceDir, ec);
    logStep("Folder clone dibersihkan: " + sourceDir.string());
    logOk(binaryName + " terpasang di " + targetBin.string());
}

static void cmdGetCompiler() {
    constexpr const char* kQuelangRepo = "https://github.com/Ad1tyzzRamadhani/quelang.git";
    constexpr const char* kCruRepo     = "https://github.com/Ad1tyzzRamadhani/Cuick-Representation-Utils-CRU.git";

    std::string cxxBin = getEnvOrDefault("CXX", "g++");
    fs::path binDir = resolveBinDir();
    fs::path cwd = fs::current_path();

    fs::path quelangDir = cwd / "quelang";
    fs::path cruDir     = cwd / "Cuick-Representation-Utils-CRU";

    buildAndInstallComponent("compiler quelang (qc)", kQuelangRepo, quelangDir, "qc", binDir, cxxBin);
    buildAndInstallComponent("CRU / IR (cru)", kCruRepo, cruDir, "cru", binDir, cxxBin);

    logOk("Semua komponen compiler & CRU siap dipakai.");
}

static void cmdMakeProject(const std::string& projectName) {
    fs::path projectDir(projectName);
    if (fs::exists(projectDir)) {
        throw std::runtime_error("Folder tujuan sudah ada: " + projectDir.string());
    }

    fs::create_directories(projectDir / "src");
    writeFile(projectDir / "config.crof", "libpath = \"src\"\n");
    writeFile(projectDir / "main.q", "int main() { return 0; }\n");

    logInfo("Proyek baru dibuat: " + projectDir.string());
    logStep("config.crof  (libpath = \"src\")");
    logStep("src/");
    logStep("main.q");
}

static void cmdInspect(const std::string& source) {
    fs::path localPath(source);
    if (fs::exists(localPath)) {
        fs::path metaPath = fs::is_directory(localPath) ? (localPath / "meta.crof") : localPath;
        PackageMeta meta = parseMetaCrof(metaPath);
        logInfo("Info paket");
        printMeta(meta);
        return;
    }

    fs::path tmpDir = makeTempCloneDir();
    try {
        logInfo("Membaca metadata dari repository...");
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
        throw std::runtime_error("libpath tidak ditemukan di config.crof");
    }

    fs::path localPath(source);
    if (fs::exists(localPath) && fs::is_directory(localPath)) {
        PackageMeta meta = parseMetaCrof(localPath / "meta.crof");
        logInfo("Memasang paket lokal...");
        printMeta(meta);

        fs::path destDir = fs::path(libPath) / meta.pacname;
        copyLibraryToLibPath(localPath, destDir, false);
        logOk("Terpasang ke " + destDir.string());
        return;
    }

    fs::path tmpDir = makeTempCloneDir();
    try {
        logInfo("Mengunduh paket dari " + source + "...");
        cloneRepo(source, tmpDir);

        PackageMeta meta = parseMetaCrof(tmpDir / "meta.crof");
        printMeta(meta);

        fs::path destDir = fs::path(libPath) / meta.pacname;
        copyLibraryToLibPath(tmpDir, destDir, false);
        logOk("Terpasang ke " + destDir.string());

        fs::remove_all(tmpDir);
    } catch (...) {
        fs::remove_all(tmpDir);
        throw;
    }
}

static void cmdList() {
    std::string libPath = loadLibPath("config.crof");
    if (libPath.empty()) {
        throw std::runtime_error("libpath tidak ditemukan di config.crof");
    }

    fs::path libRoot(libPath);
    if (!fs::exists(libRoot)) {
        logWarn("Folder libpath belum ada: " + libRoot.string());
        return;
    }

    logInfo("Paket terpasang di " + libRoot.string());
    bool foundAny = false;
    for (const auto& entry : fs::directory_iterator(libRoot)) {
        if (!entry.is_directory()) continue;
        fs::path metaFile = entry.path() / "meta.crof";
        if (fs::exists(metaFile)) {
            PackageMeta meta = parseMetaCrof(metaFile);
            std::cout << "  • " << meta.pacname << " " << color::accent << "v" << meta.version
                      << color::dim << " — " << meta.author << color::reset << "\n";
            foundAny = true;
        }
    }
    if (!foundAny) {
        logStep("(belum ada paket dengan meta.crof)");
    }
}

static fs::path resolveInstalledPkgDir(const std::string& pkgName) {
    std::string libPath = loadLibPath("config.crof");
    if (libPath.empty()) {
        throw std::runtime_error("libpath tidak ditemukan di config.crof");
    }
    fs::path pkgDir = fs::path(libPath) / pkgName;
    if (!fs::exists(pkgDir) || !fs::is_directory(pkgDir)) {
        throw std::runtime_error("Paket tidak ditemukan di libpath: " + pkgName);
    }
    return pkgDir;
}

static void cmdUpdate(const std::string& pkgName) {
    fs::path pkgDir = resolveInstalledPkgDir(pkgName);
    PackageMeta currentMeta = parseMetaCrof(pkgDir / "meta.crof");
    if (currentMeta.srcurl.empty()) {
        throw std::runtime_error("srcurl tidak ditemukan di meta.crof untuk paket: " + pkgName);
    }

    logInfo("Memperbarui paket '" + currentMeta.pacname + "' dari " + currentMeta.srcurl + "...");
    fs::path tmpDir = makeTempCloneDir("smith_update_");
    try {
        cloneRepo(currentMeta.srcurl, tmpDir);
        PackageMeta updatedMeta = parseMetaCrof(tmpDir / "meta.crof");
        copyLibraryToLibPath(tmpDir, pkgDir, false);
        fs::remove_all(tmpDir);

        logOk("Paket '" + updatedMeta.pacname + "' diperbarui di " + pkgDir.string());
        printMeta(updatedMeta);
    } catch (...) {
        fs::remove_all(tmpDir);
        throw;
    }
}

static void cmdUpdateAll() {
    std::string libPath = loadLibPath("config.crof");
    if (libPath.empty()) {
        throw std::runtime_error("libpath tidak ditemukan di config.crof");
    }

    fs::path libRoot(libPath);
    if (!fs::exists(libRoot)) {
        logWarn("Folder libpath belum ada: " + libRoot.string());
        return;
    }

    std::vector<std::string> targets;
    for (const auto& entry : fs::directory_iterator(libRoot)) {
        if (!entry.is_directory()) continue;
        fs::path metaFile = entry.path() / "meta.crof";
        if (fs::exists(metaFile)) {
            PackageMeta meta = parseMetaCrof(metaFile);
            if (!meta.srcurl.empty()) {
                targets.push_back(meta.pacname);
            } else {
                logWarn("Lewati '" + meta.pacname + "' (srcurl kosong di meta.crof)");
            }
        }
    }

    if (targets.empty()) {
        logStep("Tidak ada paket dengan srcurl untuk diperbarui.");
        return;
    }

    for (const auto& name : targets) {
        cmdUpdate(name);
    }
}

static void cmdVersion(const std::string& pkgName) {
    fs::path pkgDir = resolveInstalledPkgDir(pkgName);
    PackageMeta meta = parseMetaCrof(pkgDir / "meta.crof");
    std::cout << meta.version << "\n";
}

static void cmdDropPackage(const std::string& pkgName) {
    fs::path pkgDir = resolveInstalledPkgDir(pkgName);
    PackageMeta meta = parseMetaCrof(pkgDir / "meta.crof");
    fs::remove_all(pkgDir);
    logOk("Paket '" + meta.pacname + "' dihapus dari " + pkgDir.string());
}

static void cmdDropSelf(const char* argv0) {
    fs::path binDir = resolveBinDir();
    fs::path cruBin = binDir / "cru";
    fs::path qcBin = binDir / "qc";
    fs::path smithBin = binDir / "smith";

    if (!fs::exists(smithBin) && argv0 && *argv0 != '\0') {
        std::error_code ec;
        fs::path candidate(argv0);
        if (fs::exists(candidate, ec)) {
            smithBin = fs::weakly_canonical(candidate, ec);
        }
    }

    logWarn("Ini akan menghapus: cru, qc, dan smith.");
    std::cout << color::brand << "[smith]" << color::reset
              << " Apakah kamu yakin ingin menguninstall semuanya? [y/N]: " << std::flush;

    std::string answer;
    if (!std::getline(std::cin, answer)) {
        logStep("Dibatalkan.");
        return;
    }

    std::string normalized = toLower(trim(answer));
    if (normalized != "y" && normalized != "ya" && normalized != "yes") {
        logStep("Uninstall dibatalkan.");
        return;
    }

    auto removeIfExists = [&](const fs::path& p, const std::string& name) {
        std::error_code ec;
        if (fs::exists(p, ec)) {
            fs::remove_all(p, ec);
            if (ec) {
                throw std::runtime_error("Gagal menghapus " + name + " (" + p.string() + "): " + ec.message());
            }
            logOk("Dihapus: " + name + " (" + p.string() + ")");
        } else {
            logStep("Tidak ditemukan: " + name + " (" + p.string() + ")");
        }
    };

    removeIfExists(cruBin, "cru");
    removeIfExists(qcBin, "qc");
    removeIfExists(smithBin, "smith");
    logOk("Uninstall selesai.");
}

static void cmdInfo(const std::string& target) {
    std::string libPath = loadLibPath("config.crof");
    if (!libPath.empty()) {
        fs::path installedMeta = fs::path(libPath) / target / "meta.crof";
        if (fs::exists(installedMeta)) {
            PackageMeta meta = parseMetaCrof(installedMeta);
            logInfo("Info paket terpasang");
            printMeta(meta);
            return;
        }
    }
    cmdInspect(target);
}

static void printUsage() {
    std::cout << color::brand << "smith" << color::reset
              << color::dim << " — project, package & quelang toolchain helper\n\n" << color::reset
              << "Perintah:\n"
              << "  smith make <nama>            Buat proyek baru (config.crof, src/, main.q)\n"
              << "  smith get compiler           Pasang / update compiler qc dan CRU ke PATH\n"
              << "  smith status                 Cek keberadaan binary qc, cru, dan smith di PATH\n"
              << "  smith install <url|folder>   Pasang paket ke libpath\n"
              << "  smith update <paket|--all>   Perbarui paket (atau semua paket) dari srcurl\n"
              << "  smith list                   Lihat daftar paket terpasang\n"
              << "  smith info <paket|url|dir>   Lihat metadata paket\n"
              << "  smith version <paket>        Lihat versi paket terpasang\n"
              << "  smith drop <paket>           Hapus paket dari libpath\n"
              << "  smith drop self              Hapus cru, qc, dan smith (dengan konfirmasi)\n";
}

int main(int argc, char* argv[]) {
    try {
        if (argc < 2) {
            printUsage();
            return 1;
        }

        std::string cmd = argv[1];
        if (cmd == "help" || cmd == "-h" || cmd == "--help") {
            printUsage();
            return 0;
        } else if (cmd == "status") {
            cmdStatus();
        } else if (cmd == "get") {
            if (argc < 3) {
                throw std::runtime_error("Target kurang. Coba: smith get compiler");
            }
            std::string target = argv[2];
            if (target == "compiler" || target == "qc") {
                cmdGetCompiler();
            } else {
                throw std::runtime_error("Target 'get' tidak dikenal: " + target);
            }
        } else if (cmd == "make") {
            if (argc < 3) {
                throw std::runtime_error("Nama proyek belum diisi.");
            }
            cmdMakeProject(argv[2]);
        } else if (cmd == "install" || cmd == "add" || cmd == "push") {
            if (argc < 3) {
                throw std::runtime_error("URL repository atau path folder belum diisi.");
            }
            cmdInstall(argv[2]);
        } else if (cmd == "update" || cmd == "up") {
            if (argc < 3) {
                throw std::runtime_error("Nama paket atau --all belum diisi.");
            }
            std::string target = argv[2];
            if (target == "--all" || target == "all") {
                cmdUpdateAll();
            } else {
                cmdUpdate(target);
            }
        } else if (cmd == "inspect" || cmd == "info" || cmd == "check") {
            if (argc < 3) {
                throw std::runtime_error("URL repository atau path folder belum diisi.");
            }
            if (cmd == "info") {
                cmdInfo(argv[2]);
            } else {
                cmdInspect(argv[2]);
            }
        } else if (cmd == "version") {
            if (argc < 3) {
                throw std::runtime_error("Nama paket belum diisi.");
            }
            cmdVersion(argv[2]);
        } else if (cmd == "drop") {
            if (argc < 3) {
                throw std::runtime_error("Nama paket belum diisi (atau 'smith drop self').");
            }
            std::string target = argv[2];
            if (target == "self") {
                cmdDropSelf(argv[0]);
            } else {
                cmdDropPackage(target);
            }
        } else if (cmd == "list" || cmd == "ls") {
            cmdList();
        } else {
            printUsage();
            return 1;
        }
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << color::err << "[smith][error] " << color::reset << ex.what() << "\n";
        return 1;
    }
}
