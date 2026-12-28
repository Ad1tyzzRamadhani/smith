
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <stdexcept>

namespace fs = std::filesystem;
bool is_use_global_env = false;
static void cmdInstall(const std::string& source);
// Deklarasi fungsi milik smith yang sudah ada di file utama
//extern void cmdInstall(const std::string& source);

namespace grep_ui {
    inline constexpr const char* reset  = "\033[0m";
    inline constexpr const char* brand  = "\033[38;5;110m";
    inline constexpr const char* accent = "\033[38;5;151m";
    inline constexpr const char* warn   = "\033[38;5;222m";
    inline constexpr const char* dim    = "\033[38;5;245m";
    inline constexpr const char* err    = "\033[38;5;210m";

    inline void logInfo(const std::string& msg) {
        std::cout << brand << "[smith]" << reset << " " << msg << "\n";
    }

    inline void logStep(const std::string& msg) {
        std::cout << dim << "  · " << reset << msg << "\n";
    }

    inline void logOk(const std::string& msg) {
        std::cout << accent << "  ✓ " << reset << msg << "\n";
    }

    inline void logWarn(const std::string& msg) {
        std::cout << warn << "  ! " << reset << msg << "\n";
    }
}

namespace {

struct RepoCandidate {
    std::string full_name;      // owner/repo
    std::string clone_url;      // https://github.com/owner/repo.git
    std::string default_branch; // main / master
    std::string description;
    std::string raw_meta_crof;
    std::map<std::string, std::string> meta_fields;
};

std::string trimStr(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string stripQuotesStr(const std::string& s) {
    std::string v = trimStr(s);
    if (v.size() >= 2 &&
        ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\''))) {
        return v.substr(1, v.size() - 2);
    }
    return v;
}

std::string shellQuoteStr(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

std::string urlEncode(const std::string& value) {
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex;

    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            escaped << c;
        } else if (c == ' ') {
            escaped << "%20";
        } else {
            escaped << '%' << std::uppercase << std::setw(2) << static_cast<int>(c) << std::nouppercase;
        }
    }
    return escaped.str();
}

std::string execCommandCapture(const std::string& cmd) {
    std::string output;
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return "";

    char buf[4096];
    while (fgets(buf, sizeof(buf), pipe) != nullptr) {
        output += buf;
    }
    int rc = pclose(pipe);
    if (rc != 0 && output.empty()) {
        return "";
    }
    return output;
}

std::string toLowerStr(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool repoNameMatchesKeyword(const std::string& fullName, const std::string& keyword) {
    std::string lowerFull = toLowerStr(fullName);
    std::string lowerKw = toLowerStr(trimStr(keyword));
    if (lowerKw.empty()) return false;

    if (lowerKw.find('/') != std::string::npos) {
        return lowerFull.find(lowerKw) != std::string::npos;
    }

    size_t slash = lowerFull.find('/');
    std::string repoOnly = (slash == std::string::npos) ? lowerFull : lowerFull.substr(slash + 1);
    return repoOnly.find(lowerKw) != std::string::npos;
}

bool hasToolInPath(const std::string& tool) {
    std::string check = "command -v " + shellQuoteStr(tool) + " >/dev/null 2>&1";
    return std::system(check.c_str()) == 0;
}

std::string httpGet(const std::string& url) {
    if (hasToolInPath("curl")) {
        std::string cmd = "curl -fsSL -H 'Accept: application/vnd.github+json' "
                          "-H 'User-Agent: smith-pkg-manager' " + shellQuoteStr(url) + " 2>/dev/null";
        return execCommandCapture(cmd);
    }
    if (hasToolInPath("wget")) {
        std::string cmd = "wget -qO- --header='Accept: application/vnd.github+json' "
                          "--header='User-Agent: smith-pkg-manager' " + shellQuoteStr(url) + " 2>/dev/null";
        return execCommandCapture(cmd);
    }
    throw std::runtime_error("Perlu 'curl' atau 'wget' terpasang untuk mencari repository di GitHub.");
}

// Parser JSON string sederhana (menangani escape \", \\, \n, \t)
std::string unescapeJsonString(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            char nxt = raw[++i];
            if (nxt == '"') out.push_back('"');
            else if (nxt == '\\') out.push_back('\\');
            else if (nxt == 'n') out.push_back('\n');
            else if (nxt == 'r') out.push_back('\r');
            else if (nxt == 't') out.push_back('\t');
            else out.push_back(nxt);
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

std::string extractJsonStringField(const std::string& obj, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    size_t pos = obj.find(needle);
    if (pos == std::string::npos) return "";

    pos = obj.find(':', pos + needle.size());
    if (pos == std::string::npos) return "";
    ++pos;
    while (pos < obj.size() && (obj[pos] == ' ' || obj[pos] == '\t' || obj[pos] == '\n' || obj[pos] == '\r')) {
        ++pos;
    }
    if (pos >= obj.size() || obj[pos] != '"') return "";
    ++pos;

    std::string rawVal;
    for (; pos < obj.size(); ++pos) {
        char c = obj[pos];
        if (c == '\\' && pos + 1 < obj.size()) {
            rawVal.push_back(c);
            rawVal.push_back(obj[++pos]);
        } else if (c == '"') {
            break;
        } else {
            rawVal.push_back(c);
        }
    }
    return unescapeJsonString(rawVal);
}

std::vector<std::string> splitTopLevelJsonObjects(const std::string& itemsArray) {
    std::vector<std::string> objs;
    int depth = 0;
    bool inString = false;
    size_t objStart = std::string::npos;

    for (size_t i = 0; i < itemsArray.size(); ++i) {
        char c = itemsArray[i];
        if (inString) {
            if (c == '\\' && i + 1 < itemsArray.size()) {
                ++i;
            } else if (c == '"') {
                inString = false;
            }
            continue;
        }

        if (c == '"') {
            inString = true;
        } else if (c == '{') {
            if (depth == 0) objStart = i;
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0 && objStart != std::string::npos) {
                objs.push_back(itemsArray.substr(objStart, i - objStart + 1));
                objStart = std::string::npos;
            }
        }
    }
    return objs;
}

std::vector<RepoCandidate> searchGitHubRepos(const std::string& keyword) {
    std::string trimmed = trimStr(keyword);
    std::vector<RepoCandidate> found;

    // 1. Jika kata kunci berbentuk "owner/repo", cek endpoint repo langsung terlebih dulu
    size_t slashPos = trimmed.find('/');
    if (slashPos != std::string::npos && slashPos > 0 && slashPos + 1 < trimmed.size()) {
        std::string repoApiUrl = "https://api.github.com/repos/" + urlEncode(trimmed);
        std::string singleJson = httpGet(repoApiUrl);
        if (!singleJson.empty()) {
            RepoCandidate direct;
            direct.full_name = extractJsonStringField(singleJson, "full_name");
            direct.clone_url = extractJsonStringField(singleJson, "clone_url");
            direct.default_branch = extractJsonStringField(singleJson, "default_branch");
            direct.description = extractJsonStringField(singleJson, "description");
            if (direct.default_branch.empty()) direct.default_branch = "main";
            if (!direct.full_name.empty() && !direct.clone_url.empty()) {
                found.push_back(std::move(direct));
                return found;
            }
        }
    }
    std::string q = urlEncode(keyword + " in:name");
    std::string url = "https://api.github.com/search/repositories?q=" + q + "&sort=updated&per_page=30";
    std::string json = httpGet(url);
    if (json.empty()) {
        throw std::runtime_error("Gagal mengambil data pencarian dari GitHub API.");
    }

    size_t itemsKey = json.find("\"items\"");
    if (itemsKey == std::string::npos) {
        return {};
    }
    size_t arrStart = json.find('[', itemsKey);
    if (arrStart == std::string::npos) {
        return {};
    }

    int depth = 0;
    bool inStr = false;
    size_t arrEnd = std::string::npos;
    for (size_t i = arrStart; i < json.size(); ++i) {
        char c = json[i];
        if (inStr) {
            if (c == '\\' && i + 1 < json.size()) ++i;
            else if (c == '"') inStr = false;
            continue;
        }
        if (c == '"') inStr = true;
        else if (c == '[') ++depth;
        else if (c == ']') {
            --depth;
            if (depth == 0) {
                arrEnd = i;
                break;
            }
        }
    }
    if (arrEnd == std::string::npos) return {};

    std::string itemsSlice = json.substr(arrStart, arrEnd - arrStart + 1);
    std::vector<std::string> rawObjs = splitTopLevelJsonObjects(itemsSlice);
    for (const auto& obj : rawObjs) {
        RepoCandidate cand;
        cand.full_name = extractJsonStringField(obj, "full_name");
        cand.clone_url = extractJsonStringField(obj, "clone_url");
        cand.default_branch = extractJsonStringField(obj, "default_branch");
        cand.description = extractJsonStringField(obj, "description");
        if (cand.default_branch.empty()) cand.default_branch = "main";
        if (!cand.full_name.empty() && !cand.clone_url.empty()) {
            found.push_back(std::move(cand));
        }
    }
    return found;
}

bool fetchAndParseMetaCrof(RepoCandidate& repo) {
    std::vector<std::string> branches = {repo.default_branch};
    if (repo.default_branch != "main") branches.push_back("main");
    if (repo.default_branch != "master") branches.push_back("master");

    std::string content;
    for (const auto& br : branches) {
        std::string rawUrl = "https://raw.githubusercontent.com/" + repo.full_name + "/" + br + "/meta.crof";
        content = httpGet(rawUrl);
        if (!content.empty()) break;
    }

    if (content.empty()) return false;

    std::map<std::string, std::string> fields;
    std::istringstream iss(content);
    std::string line;
    while (std::getline(iss, line)) {
        // Hapus komentar di luar tanda kutip
        std::string clean;
        bool inD = false, inS = false;
        for (size_t i = 0; i < line.size(); ++i) {
            char c = line[i];
            if (c == '"' && !inS) { inD = !inD; clean.push_back(c); }
            else if (c == '\'' && !inD) { inS = !inS; clean.push_back(c); }
            else if (!inD && !inS && c == '#') break;
            else if (!inD && !inS && c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
            else clean.push_back(c);
        }
        clean = trimStr(clean);
        if (clean.empty()) continue;

        size_t eq = clean.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trimStr(clean.substr(0, eq));
        std::string v = stripQuotesStr(clean.substr(eq + 1));
        if (!k.empty()) {
            fields[k] = v;
        }
    }

    if (fields.find("pacname") == fields.end() || fields["pacname"].empty()) {
        return false;
    }

    repo.raw_meta_crof = content;
    repo.meta_fields = std::move(fields);
    return true;
}

void printMatchedRepoList(const std::string& keyword, const std::vector<RepoCandidate>& repos) {
    using namespace grep_ui;
    logInfo("Hasil pencarian repo dengan meta.crof untuk \"" + keyword + "\" (" +
            std::to_string(repos.size()) + " ditemukan):");

    for (size_t i = 0; i < repos.size(); ++i) {
        const auto& r = repos[i];
        std::cout << "\n  " << brand << "[" << (i + 1) << "]" << reset
                  << " " << accent << r.full_name << reset
                  << dim << " (" << r.clone_url << ")" << reset << "\n";

        if (!r.description.empty()) {
            std::cout << dim << "      deskripsi : " << reset << r.description << "\n";
        }

        std::cout << dim << "      meta.crof :" << reset << "\n";
        std::istringstream iss(r.raw_meta_crof);
        std::string mline;
        while (std::getline(iss, mline)) {
            std::string t = trimStr(mline);
            if (t.empty()) continue;
            std::cout << dim << "        │ " << reset << t << "\n";
        }
    }
    std::cout << "\n";
}

} // namespace

int grep(const std::string& keyword, int count) {
    using namespace grep_ui;

    if (trimStr(keyword).empty()) {
        throw std::runtime_error("Kata kunci pencarian belum diisi. Contoh: smith grep \"math\"");
    }

    logInfo("Mencari repository GitHub dengan nama mengandung \"" + keyword + "\"...");
    logStep("Menghubungi GitHub API dan memeriksa keberadaan meta.crof");

    std::vector<RepoCandidate> candidates = searchGitHubRepos(keyword);
    std::vector<RepoCandidate> validPackages;

    for (auto& cand : candidates) {
        int total = 0;
        logStep("Ditemukan " + cand.full_name + " , memeriksa...");
        if (repoNameMatchesKeyword(cand.full_name, keyword))
        if (fetchAndParseMetaCrof(cand)) {
            validPackages.push_back(std::move(cand));
            total++;
            if(total == count) break;
        }
    }

    if (validPackages.empty()) {
        logWarn("Tidak ditemukan repository bernama \"" + keyword + "\" yang memiliki meta.crof valid.");
        return 0;
    }

    printMatchedRepoList(keyword, validPackages);

    std::cout << brand << "[smith]" << reset
              << " Pilih nomor paket untuk diinstal [1-" << validPackages.size()
              << ", 0/Enter untuk batal]: " << std::flush;

    std::string input;
    if (!std::getline(std::cin, input)) {
        logStep("Dibatalkan.");
        return 0;
    }

    input = trimStr(input);
    if (input.empty() || input == "0") {
        logStep("Instalasi dibatalkan.");
        return 0;
    }

    int choice = 0;
    try {
        size_t idx = 0;
        choice = std::stoi(input, &idx);
        if (idx != input.size() || choice < 1 || choice > static_cast<int>(validPackages.size())) {
            throw std::runtime_error("Pilihan nomor tidak valid: " + input);
        }
    } catch (const std::exception&) {
        throw std::runtime_error("Input nomor tidak valid: " + input);
    }

    const RepoCandidate& selected = validPackages[static_cast<size_t>(choice - 1)];
    logOk("Memilih [" + std::to_string(choice) + "] " + selected.full_name);
    cmdInstall(selected.clone_url);
    return 0;
}
