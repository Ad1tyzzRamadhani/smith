#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <regex>
#include <filesystem>
#include <stdexcept>
#include <cstdlib>
#include <chrono>
#include <charconv>
#include <string_view>
#include "grep_smith.cpp"

bool is_use_global_env = false;

namespace fs = std::filesystem;

namespace color {
    inline constexpr const char* reset  = "\033[0m";
    inline constexpr const char* blue   = "\033[38;5;75m";   // soft sky blue
    inline constexpr const char* purple = "\033[38;5;141m";  // soft lavender/violet
    inline constexpr const char* green  = "\033[38;5;114m";  // soft mint/emerald green
    inline constexpr const char* dim    = "\033[38;5;246m";  // muted gray
    inline constexpr const char* err    = "\033[38;5;204m";  // soft rose/coral
}

struct PackageMeta {
    std::string pacname;
    std::string version;
    std::string author;
    std::string srcurl;
    std::map<std::string, std::string> fields;
};

static void logInfo(const std::string& msg) {
    std::cout << color::blue << "[smith]" << color::reset
              << color::purple << " ~ " << color::reset << msg << "\n";
}

static void logStep(const std::string& msg) {
    std::cout << color::purple << "  ->" << color::reset
              << color::dim << " " << msg << color::reset << "\n";
}

static void logOk(const std::string& msg) {
    std::cout << color::green << "  ok!" << color::reset << " " << msg << "\n";
}

static void logWarn(const std::string& msg) {
    std::cout << color::purple << "  !" << color::reset
              << color::blue << " " << msg << color::reset << "\n";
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

static std::string stripCommentsOutsideQuotes(const std::string& line) {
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
    return cleaned;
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
    std::string pathEnv = getEnvOrDefault("PATH");
    if (!pathEnv.empty()) {
        size_t pos = pathEnv.find(':');
        std::string firstDir = (pos == std::string::npos) ? pathEnv : pathEnv.substr(0, pos);
        if (!firstDir.empty()) {
            return fs::path(firstDir);
        }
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
        std::cout << color::green << "  ok! " << color::reset
                  << color::blue << binName << color::reset
                  << color::purple << " -> " << color::reset << inPath << "\n";
        return;
    }

    std::error_code ec;
    fs::path inPrefix = fallbackBinDir / binName;
    if (fs::exists(inPrefix, ec) && fs::is_regular_file(inPrefix, ec)) {
        std::cout << color::purple << "  ! " << color::reset
                  << color::blue << binName << color::reset
                  << color::dim << " found at " << inPrefix.string()
                  << " (not in PATH)" << color::reset << "\n";
    } else {
        std::cout << color::err << "  x " << color::reset
                  << color::blue << binName << color::reset
                  << color::dim << " not found in PATH" << color::reset << "\n";
    }
}

static void cmdStatus() {
    fs::path binDir = resolveBinDir();
    logInfo("Toolchain binary status");
    printBinaryStatus("qc", binDir);
    printBinaryStatus("cru", binDir);
    printBinaryStatus("smith", binDir);
}

static std::string readFile(const fs::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Failed to open file: " + path.string());
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

static void writeFile(const fs::path& path, const std::string& content) {
    std::ofstream file(path);
    if (!file) {
        throw std::runtime_error("Failed to write file: " + path.string());
    }
    file << content;
}

static std::string loadLibPath(const fs::path& configPath = "config.crof") {
    if (is_use_global_env) {
        std::string envLibPath = getEnvOrDefault("Q_LIB_PATH");
        if (envLibPath.empty()) {
            throw std::runtime_error(
                "Q_LIB_PATH is not set or empty while using -globalib."
            );
        }
        if (envLibPath.back() != '/' && envLibPath.back() != '\\') {
            envLibPath += '/';
        }
        return envLibPath;
    }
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
        line = trim(stripCommentsOutsideQuotes(line));
        if (line.empty()) continue;

        size_t eqPos = line.find('=');
        if (eqPos == std::string::npos) continue;

        std::string key = trim(line.substr(0, eqPos));
        std::string val = stripQuotes(line.substr(eqPos + 1));

        meta.fields[key] = val;
        if (key == "pacname") meta.pacname = val;
        else if (key == "version") meta.version = val;
        else if (key == "author") meta.author = val;
        else if (key == "srcurl") meta.srcurl = val;
    }

    if (meta.pacname.empty()) {
        throw std::runtime_error("Invalid meta.crof: 'pacname' is empty.");
    }
    if (meta.version.empty()) meta.version = "0.0.0";
    if (meta.author.empty()) meta.author = "unknown";

    return meta;
}

static void printMeta(const PackageMeta& meta) {
    std::cout << color::purple << "  package : " << color::reset << color::blue << meta.pacname << color::reset << "\n";
    std::cout << color::purple << "  version : " << color::reset << color::green << meta.version << color::reset << "\n";
    std::cout << color::purple << "  author  : " << color::reset << meta.author << "\n";
    if (!meta.srcurl.empty()) {
        std::cout << color::purple << "  srcurl  : " << color::reset << color::dim << meta.srcurl << color::reset << "\n";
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
        throw std::runtime_error("Failed to clone repository: " + repoUrl);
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

static bool isInteger(std::string_view s) {
    long long val;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
    return ec == std::errc() && ptr == s.data() + s.size();
}

static void injectNativeTargetIntoMetaCpp(const fs::path& repoDir, const std::string& targetArch) {
    if (targetArch.empty()) return;

    fs::path rootMeta = repoDir / "meta.cpp";
    fs::path mainMeta = repoDir / "main" / "meta.cpp";
    fs::path metaFile;

    if (fs::exists(rootMeta) && fs::is_regular_file(rootMeta)) {
        metaFile = rootMeta;
    } else if (fs::exists(mainMeta) && fs::is_regular_file(mainMeta)) {
        metaFile = mainMeta;
    } else {
        throw std::runtime_error("meta.cpp not found in quelang root or main/ directory.");
    }

    std::string content = readFile(metaFile);
    std::regex nativeTargetRegex(R"REGEX((native_target\s*=\s*")[^"]*("))REGEX");
    if (!std::regex_search(content, nativeTargetRegex)) {
        throw std::runtime_error("native_target variable not found in " + metaFile.string());
    }

    std::string updated = std::regex_replace(content, nativeTargetRegex, "$1" + targetArch + "$2");
    writeFile(metaFile, updated);
    logStep("Set native_target = \"" + targetArch + "\" in " + metaFile.string());
}

static void buildAndInstallComponent(
    const std::string& label,
    const std::string& repoUrl,
    const fs::path& sourceDir,
    const std::string& binaryName,
    const fs::path& binDir,
    const std::string& cxxBin,
    const std::string& targetArch = ""
) {
    logInfo("Setting up " + label + "...");

    if (fs::exists(sourceDir)) {
        fs::remove_all(sourceDir);
    }
    logStep("Cloning " + repoUrl);
    cloneRepo(repoUrl, sourceDir);

    if (!targetArch.empty()) {
        injectNativeTargetIntoMetaCpp(sourceDir, targetArch);
    }

    fs::path mainCpp = sourceDir / "main.cpp";
    if (!fs::exists(mainCpp)) {
        throw std::runtime_error("main.cpp not found in " + label + ": " + sourceDir.string());
    }

    fs::path builtBin = sourceDir / binaryName;
    logStep("Compiling " + binaryName + " with " + cxxBin + " (-std=c++17 -O2)...");
    std::string compileCmd = "cd " + shellsQuote(sourceDir.string()) + " && " +
                             shellsQuote(cxxBin) + " -std=c++17 -O2 main.cpp -o " + shellsQuote(binaryName);
    if (std::system(compileCmd.c_str()) != 0 || !fs::exists(builtBin)) {
        throw std::runtime_error("Failed to compile " + binaryName + ".");
    }

    fs::create_directories(binDir);
    fs::path targetBin = binDir / binaryName;
    std::string installCmd = "chmod +x " + shellsQuote(builtBin.string()) + " && mv " +
                             shellsQuote(builtBin.string()) + " " + shellsQuote(targetBin.string());
    if (std::system(installCmd.c_str()) != 0) {
        throw std::runtime_error("Failed to move " + binaryName + " to " + targetBin.string());
    }

    std::error_code ec;
    fs::remove_all(sourceDir, ec);
    logStep("Cleaned up temporary folder: " + sourceDir.string());
    logOk(binaryName + " installed at " + targetBin.string());
}

static void cmdGetCompiler(const std::string& targetArch) {
    constexpr const char* kQuelangRepo = "https://github.com/Ad1tyzzRamadhani/quelang.git";
    constexpr const char* kCruRepo     = "https://github.com/Ad1tyzzRamadhani/Cuick-Representation-Utils-CRU.git";

    std::string cxxBin = getEnvOrDefault("CXX", "g++");
    fs::path binDir = resolveBinDir();
    fs::path cwd = fs::current_path();

    fs::path quelangDir = cwd / "quelang";
    fs::path cruDir     = cwd / "Cuick-Representation-Utils-CRU";

    buildAndInstallComponent("quelang compiler (qc)", kQuelangRepo, quelangDir, "qc", binDir, cxxBin, targetArch);
    buildAndInstallComponent("CRU / IR (cru)", kCruRepo, cruDir, "cru", binDir, cxxBin, "");

    logOk("All compiler & CRU components are ready.");
}

static void cmdMakeProject(const std::string& projectName) {
    fs::path projectDir(projectName);
    if (fs::exists(projectDir)) {
        throw std::runtime_error("Target directory already exists: " + projectDir.string());
    }

    fs::create_directories(projectDir / "src");
    writeFile(projectDir / "config.crof", "libpath = \"src\"\n");
    writeFile(projectDir / "main.q", "int main() { return 0; }\n");

    logInfo("Created project: " + projectDir.string());
    logStep("config.crof  (libpath = \"src\")");
    logStep("src/");
    logStep("main.q");
}

static void cmdInspect(const std::string& source) {
    fs::path localPath(source);
    if (fs::exists(localPath)) {
        fs::path metaPath = fs::is_directory(localPath) ? (localPath / "meta.crof") : localPath;
        PackageMeta meta = parseMetaCrof(metaPath);
        logInfo("Package info");
        printMeta(meta);
        return;
    }

    fs::path tmpDir = makeTempCloneDir();
    try {
        logInfo("Fetching metadata from repository...");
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
        logInfo("Installing local package...");
        printMeta(meta);

        fs::path destDir = fs::path(libPath) / meta.pacname;
        copyLibraryToLibPath(localPath, destDir, false);
        logOk("Installed to " + destDir.string());
        return;
    }

    fs::path tmpDir = makeTempCloneDir();
    try {
        logInfo("Downloading package from " + source + "...");
        cloneRepo(source, tmpDir);

        PackageMeta meta = parseMetaCrof(tmpDir / "meta.crof");
        printMeta(meta);

        fs::path destDir = fs::path(libPath) / meta.pacname;
        copyLibraryToLibPath(tmpDir, destDir, false);
        logOk("Installed to " + destDir.string());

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
        logWarn("libpath directory does not exist yet: " + libRoot.string());
        return;
    }

    logInfo("Installed packages in " + libRoot.string());
    bool foundAny = false;
    for (const auto& entry : fs::directory_iterator(libRoot)) {
        if (!entry.is_directory()) continue;
        fs::path metaFile = entry.path() / "meta.crof";
        if (fs::exists(metaFile)) {
            PackageMeta meta = parseMetaCrof(metaFile);
            std::cout << color::purple << "  ~ " << color::reset
                      << color::blue << meta.pacname << color::reset << " "
                      << color::green << "v" << meta.version << color::reset
                      << color::dim << " — " << meta.author << color::reset << "\n";
            foundAny = true;
        }
    }
    if (!foundAny) {
        logStep("(no packages with meta.crof found)");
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

static void cmdUpdate(const std::string& pkgName) {
    fs::path pkgDir = resolveInstalledPkgDir(pkgName);
    PackageMeta currentMeta = parseMetaCrof(pkgDir / "meta.crof");
    if (currentMeta.srcurl.empty()) {
        throw std::runtime_error("srcurl not found in meta.crof for package: " + pkgName);
    }

    logInfo("Updating package '" + currentMeta.pacname + "' from " + currentMeta.srcurl + "...");
    fs::path tmpDir = makeTempCloneDir("smith_update_");
    try {
        cloneRepo(currentMeta.srcurl, tmpDir);
        PackageMeta updatedMeta = parseMetaCrof(tmpDir / "meta.crof");
        copyLibraryToLibPath(tmpDir, pkgDir, false);
        fs::remove_all(tmpDir);

        logOk("Updated package '" + updatedMeta.pacname + "' in " + pkgDir.string());
        printMeta(updatedMeta);
    } catch (...) {
        fs::remove_all(tmpDir);
        throw;
    }
}

static void cmdUpdateAll() {
    std::string libPath = loadLibPath("config.crof");
    if (libPath.empty()) {
        throw std::runtime_error("libpath not found in config.crof");
    }

    fs::path libRoot(libPath);
    if (!fs::exists(libRoot)) {
        logWarn("libpath directory does not exist yet: " + libRoot.string());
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
                logWarn("Skipping '" + meta.pacname + "' (empty srcurl in meta.crof)");
            }
        }
    }

    if (targets.empty()) {
        logStep("No packages with srcurl to update.");
        return;
    }

    for (const auto& name : targets) {
        cmdUpdate(name);
    }
}

static std::vector<std::string> tokenizeQuotedArgs(const std::string& text) {
    std::vector<std::string> tokens;
    std::string cur;
    bool inQuote = false;
    char quoteChar = '\0';

    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (inQuote) {
            if (c == quoteChar) {
                inQuote = false;
                tokens.push_back(cur);
                cur.clear();
            } else {
                cur.push_back(c);
            }
        } else {
            if (c == '"' || c == '\'') {
                inQuote = true;
                quoteChar = c;
                cur.clear();
            } else if (c == ' ' || c == '\t') {
                if (!cur.empty()) {
                    tokens.push_back(cur);
                    cur.clear();
                }
            } else {
                cur.push_back(c);
            }
        }
    }
    if (!cur.empty()) {
        tokens.push_back(cur);
    }
    return tokens;
}

static std::string resolveBuildPlaceholders(
    const std::string& input,
    const std::map<std::string, std::string>& vars,
    const std::string& libPath
) {
    std::string out;
    out.reserve(input.size());

    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '{') {
            size_t closePos = input.find('}', i + 1);
            if (closePos != std::string::npos) {
                std::string key = trim(input.substr(i + 1, closePos - (i + 1)));
                if (key == "/libpath") {
                    std::string lp = libPath;
                    if (!lp.empty() && lp.back() == '/') lp.pop_back();
                    out += lp;
                } else if (key == "libpath") {
                    out += libPath;
                } else {
                    auto it = vars.find(key);
                    if (it != vars.end()) {
                        out += it->second;
                    } else {
                        out.append(input, i, closePos - i + 1);
                    }
                }
                i = closePos;
                continue;
            }
        }
        out.push_back(input[i]);
    }
    return out;
}

static std::string queryPackageMetaField(const std::string& pkgName, const std::string& fieldName) {
    fs::path pkgDir = resolveInstalledPkgDir(pkgName);
    PackageMeta meta = parseMetaCrof(pkgDir / "meta.crof");

    if (fieldName == "dir" || fieldName == "path") {
        return pkgDir.string();
    }
    auto it = meta.fields.find(fieldName);
    if (it == meta.fields.end()) {
        throw std::runtime_error("Field '" + fieldName + "' not found in meta.crof for '" + pkgName + "'");
    }
    return it->second;
}

static void cmdBuild() {
    fs::path buildFile = fs::current_path() / "build.crof";
    if (!fs::exists(buildFile) || !fs::is_regular_file(buildFile)) {
        throw std::runtime_error("build.crof not found in current directory.");
    }

    std::string libPath = loadLibPath("config.crof");
    std::map<std::string, std::string> vars;
    std::vector<std::string> runCmds;

    logInfo("Reading build.crof...");
    std::istringstream iss(readFile(buildFile));
    std::string line;
    size_t lineNo = 0;

    while (std::getline(iss, line)) {
        ++lineNo;
        line = trim(stripCommentsOutsideQuotes(line));
        if (line.empty()) continue;

        if (line.rfind("run", 0) == 0 && (line.size() == 3 || line[3] == ' ' || line[3] == '\t' || line[3] == '"')) {
            std::string rest = trim(line.substr(3));
            std::string cmdText = stripQuotes(rest);
            if (cmdText.empty()) {
                throw std::runtime_error("Empty run command at line " + std::to_string(lineNo));
            }
            runCmds.push_back(cmdText);
            continue;
        }

        size_t eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            throw std::runtime_error("Unrecognized syntax in build.crof at line " + std::to_string(lineNo) + ": " + line);
        }

        std::string varName = trim(line.substr(0, eqPos));
        std::string rhs = trim(line.substr(eqPos + 1));

        if (varName.empty()) {
            throw std::runtime_error("Empty variable name at line " + std::to_string(lineNo));
        }

        if (rhs.rfind("get package", 0) == 0) {
            std::string argsPart = trim(rhs.substr(11));
            std::vector<std::string> args = tokenizeQuotedArgs(argsPart);
            if (args.size() < 2) {
                throw std::runtime_error("Invalid 'get package \"name\" \"field\"' at line " + std::to_string(lineNo));
            }
            std::string pkgName = resolveBuildPlaceholders(args[0], vars, libPath);
            std::string fieldName = resolveBuildPlaceholders(args[1], vars, libPath);
            vars[varName] = queryPackageMetaField(pkgName, fieldName);
        } else {
            std::string rawVal = stripQuotes(rhs);
            vars[varName] = resolveBuildPlaceholders(rawVal, vars, libPath);
        }
    }

    for (const auto& rawCmd : runCmds) {
        std::string finalCmd = resolveBuildPlaceholders(rawCmd, vars, libPath);
        logStep("run: " + finalCmd);
        int status = std::system(finalCmd.c_str());
        if (status != 0) {
            throw std::runtime_error("Command failed (exit " + std::to_string(status) + "): " + finalCmd);
        }
    }

    logOk("Build complete.");
}

static void cmdDropPackage(const std::string& pkgName) {
    fs::path pkgDir = resolveInstalledPkgDir(pkgName);
    PackageMeta meta = parseMetaCrof(pkgDir / "meta.crof");
    fs::remove_all(pkgDir);
    logOk("Removed package '" + meta.pacname + "' from " + pkgDir.string());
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

    logWarn("This will remove: cru, qc, and smith.");
    std::cout << color::blue << "[smith]" << color::reset
              << color::purple << " ~ " << color::reset
              << "Are you sure you want to uninstall everything? [y/N]: " << std::flush;

    std::string answer;
    if (!std::getline(std::cin, answer)) {
        logStep("Cancelled.");
        return;
    }

    std::string normalized = toLower(trim(answer));
    if (normalized != "y" && normalized != "yes") {
        logStep("Uninstall cancelled.");
        return;
    }

    auto removeIfExists = [&](const fs::path& p, const std::string& name) {
        std::error_code ec;
        if (fs::exists(p, ec)) {
            fs::remove_all(p, ec);
            if (ec) {
                throw std::runtime_error("Failed to remove " + name + " (" + p.string() + "): " + ec.message());
            }
            logOk("Removed: " + name + " (" + p.string() + ")");
        } else {
            logStep("Not found: " + name + " (" + p.string() + ")");
        }
    };

    removeIfExists(cruBin, "cru");
    removeIfExists(qcBin, "qc");
    removeIfExists(smithBin, "smith");
    logOk("Uninstall complete.");
}

static void cmdInfo(const std::string& target) {
    std::string libPath = loadLibPath("config.crof");
    if (!libPath.empty()) {
        fs::path installedMeta = fs::path(libPath) / target / "meta.crof";
        if (fs::exists(installedMeta)) {
            PackageMeta meta = parseMetaCrof(installedMeta);
            logInfo("Installed package info");
            printMeta(meta);
            return;
        }
    }
    cmdInspect(target);
}

static void printUsage() {
    std::cout << color::blue << "smith" << color::reset
              << color::purple << " ~ " << color::reset
              << color::green << "quelang toolchain & package helper\n\n" << color::reset
              << color::blue << "Commands:\n" << color::reset
              << "  smith new <name>                    Create a new project (config.crof, src/, main.q)\n"
              << "  smith get compiler [-target=<arch>]  Install or update qc and CRU to PATH\n"
              << "  smith status                         Check qc, cru, and smith binaries in PATH\n"
              << "  smith build                          Run build steps from build.crof\n"
              << "  smith install <url|dir>              Install package into libpath\n"
              << "  smith update <pkg|-all>               Update package(s) from srcurl\n"
              << "  smith list                           List installed packages\n"
              << "  smith info <pkg|url|dir>             Show package metadata\n"
              << "  smith grep [-cnt N] <keyword>        Search GitHub repos with meta.crof & install\n"
              << "  smith drop <pkg>                     Remove package from libpath\n"
              << "  -globalib                            Use $Q_LIB_PATH as libpath (ignore config.crof)\n"
              << "  smith drop self                      Remove cru, qc, and smith (with confirmation)\n";
}

int main(int argc, char* argv[]) {
    try {
        std::vector<std::string> args;
        args.reserve(static_cast<size_t>(argc));
        args.emplace_back(argv[0]);

        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-globalib") {
                is_use_global_env = true;
            } else {
                args.push_back(std::move(a));
            }
        }

        if (args.size() < 2) {
            printUsage();
            return 1;
        }

        std::string cmd = args[1];
        if (cmd == "help" || cmd == "-h") {
            printUsage();
            return 0;
        } else if (cmd == "status") {
            cmdStatus();
        } else if (cmd == "build") {
            cmdBuild();
        } else if (cmd == "grep") {
            if (args.size() < 3) {
                throw std::runtime_error("Missing keyword. Try: smith grep \"package_name\"");
            }
            int count = 1;
            std::string kw = args[2];
            size_t namec = 3;
            (void)namec;
            if (kw == "-cnt") {
                if (args.size() < 5) {
                    throw std::runtime_error("Incomplete -cnt flag. Try: smith grep -cnt 5 \"package_name\"");
                }
                count = std::stoi(args[3]);
                namec = 5;
                kw = args[4];
            }
            return grep(kw, count);
        } else if (cmd == "get") {
            if (args.size() < 3) {
                throw std::runtime_error("Missing target. Try: smith get compiler");
            }
            std::string target = args[2];
            if (target == "compiler") {
                std::string targetArch;
                for (size_t i = 3; i < args.size(); ++i) {
                    const std::string& opt = args[i];
                    constexpr std::string_view kPrefix = "-target=";
                    if (opt.rfind(kPrefix, 0) == 0) {
                        targetArch = opt.substr(kPrefix.size());
                    } else if (opt == "-target" && i + 1 < args.size()) {
                        targetArch = args[++i];
                    } else {
                        throw std::runtime_error("Unknown option for 'get compiler': " + opt);
                    }
                }
                cmdGetCompiler(targetArch);
            } else {
                throw std::runtime_error("Unknown 'get' target: " + target);
            }
        } else if (cmd == "new") {
            if (args.size() < 3) {
                throw std::runtime_error("Project name is required.");
            }
            cmdMakeProject(args[2]);
        } else if (cmd == "install" || cmd == "add") {
            if (args.size() < 3) {
                throw std::runtime_error("Repository URL or directory path is required.");
            }
            cmdInstall(args[2]);
        } else if (cmd == "update" || cmd == "up") {
            if (args.size() < 3) {
                throw std::runtime_error("Package name or -all is required.");
            }
            std::string target = args[2];
            if (target == "-all") {
                cmdUpdateAll();
            } else {
                cmdUpdate(target);
            }
        } else if (cmd == "inspect" || cmd == "info" || cmd == "check") {
            if (args.size() < 3) {
                throw std::runtime_error("Repository URL or directory path is required.");
            }
            if (cmd == "info") {
                cmdInfo(args[2]);
            } else {
                cmdInspect(args[2]);
            }
        } else if (cmd == "drop") {
            if (args.size() < 3) {
                throw std::runtime_error("Package name is required (or 'smith drop self').");
            }
            std::string target = args[2];
            if (target == "self") {
                cmdDropSelf(args[0].c_str());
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
        std::cerr << color::err << "[smith][oops] " << color::reset << ex.what() << "\n";
        return 1;
    }
}
