// SPDX-License-Identifier: GPL-3.0-only
#include "Host.h"
#include "pack/Registry.h"
#include "ll/api/mod/NativeMod.h"
#include <nlohmann/json.hpp>
#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cwctype>
#include <fstream>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <vector>

namespace bt::host {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

constexpr DWORD kCompileTimeoutMs = 60000;
constexpr std::uintmax_t kMaxJsonBytes = 8u * 1024u * 1024u;
constexpr std::uintmax_t kMaxConfigBytes = 64u * 1024u;

auto& logger() { return ll::mod::NativeMod::current()->getLogger(); }

fs::path modRoot() {
    auto mod = ll::mod::NativeMod::current();
    if (!mod) return {};
    std::error_code ec;
    auto dir = mod->getModDir();
    if (dir.empty()) return {};
    return fs::absolute(dir, ec).lexically_normal();
}

bool isLinkLike(fs::path const& path) {
    std::error_code ec;
    auto status = fs::symlink_status(path, ec);
    if (ec || status.type() == fs::file_type::not_found) return false;
    if (fs::is_symlink(status)) return true;
#ifdef _WIN32
    const auto attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
#endif
    return false;
}

bool regularFile(fs::path const& path) {
    std::error_code ec;
    auto st = fs::symlink_status(path, ec);
    return !ec && !fs::is_symlink(st) && fs::is_regular_file(st);
}

bool regularDirectory(fs::path const& path) {
    std::error_code ec;
    auto st = fs::symlink_status(path, ec);
    return !ec && !fs::is_symlink(st) && fs::is_directory(st);
}

bool contained(fs::path const& base, fs::path const& target) {
    std::error_code ec;
    auto a = fs::absolute(base, ec).lexically_normal();
    if (ec) return false;
    auto b = fs::absolute(target, ec).lexically_normal();
    if (ec) return false;
    auto ai = a.begin();
    auto bi = b.begin();
    for (; ai != a.end(); ++ai, ++bi) {
        if (bi == b.end()) return false;
#ifdef _WIN32
        auto left = ai->wstring();
        auto right = bi->wstring();
        std::transform(left.begin(), left.end(), left.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
        std::transform(right.begin(), right.end(), right.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
        if (left != right) return false;
#else
        if (*ai != *bi) return false;
#endif
    }
    return true;
}

bool readBytes(fs::path const& path, std::vector<char>& output, std::uintmax_t limit, std::string* error = nullptr) {
    output.clear();
    if (!regularFile(path)) {
        if (error) *error = "not a regular file";
        return false;
    }
    std::error_code ec;
    auto size = fs::file_size(path, ec);
    if (ec || size > limit) {
        if (error) *error = "file too large or unavailable";
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "cannot open file";
        return false;
    }
    output.resize(size_t(size));
    if (size && !in.read(output.data(), std::streamsize(size))) {
        if (error) *error = "cannot read file";
        return false;
    }
    return true;
}

bool readText(fs::path const& path, std::string& output, std::uintmax_t limit = kMaxJsonBytes) {
    std::vector<char> bytes;
    if (!readBytes(path, bytes, limit)) return false;
    output.assign(bytes.begin(), bytes.end());
    return true;
}

bool utf8ToWide(std::string const& text, std::wstring& output) {
    output.clear();
    if (text.empty()) return true;
    int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), nullptr, 0);
    if (size <= 0) return false;
    output.resize(size_t(size));
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), output.data(), size) == size;
}

bool atomicWriteBytes(fs::path const& path, void const* data, size_t size, std::string* error = nullptr) {
    auto parent = path.parent_path();
    std::error_code ec;
    fs::create_directories(parent, ec);
    if (ec || !regularDirectory(parent)) {
        if (error) *error = "cannot create parent directory";
        return false;
    }
    if (isLinkLike(path)) {
        if (error) *error = "refusing to replace link-like path";
        return false;
    }
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto temp = parent / ("." + path.filename().string() + ".tmp-" + std::to_string(GetCurrentProcessId()) + "-" +
                          std::to_string(stamp));
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (error) *error = "cannot create temporary file";
        return false;
    }
    bool ok = true;
    size_t offset = 0;
    auto const* bytes = static_cast<char const*>(data);
    while (offset < size) {
        DWORD chunk = DWORD(std::min<size_t>(size - offset, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(file, bytes + offset, chunk, &written, nullptr) || written != chunk) {
            ok = false;
            break;
        }
        offset += written;
    }
    if (ok) FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) ok = false;
    if (!ok) DeleteFileW(temp.c_str());
    if (!ok && error) *error = "atomic replace failed";
    return ok;
}

bool atomicWriteText(fs::path const& path, std::string const& text, std::string* error = nullptr) {
    return atomicWriteBytes(path, text.data(), text.size(), error);
}

std::string jsonText(Json const& value) {
    return value.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
}

bool parseJsonText(std::string const& text, Json& output) {
    output = Json::parse(text, nullptr, false);
    return !output.is_discarded();
}

std::uint64_t hashBytes(std::uint64_t hash, void const* data, size_t size) {
    auto const* p = static_cast<unsigned char const*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= p[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

bool hashFile(fs::path const& path, std::uint64_t& hash) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::array<char, 65536> buffer{};
    std::error_code ec;
    auto size = fs::file_size(path, ec);
    if (ec) return false;
    auto sizeText = std::to_string(size);
    hash = hashBytes(hash, sizeText.data(), sizeText.size());
    while (in) {
        in.read(buffer.data(), std::streamsize(buffer.size()));
        auto got = in.gcount();
        if (got > 0) hash = hashBytes(hash, buffer.data(), size_t(got));
    }
    return in.eof();
}

bool hashTree(fs::path const& root, std::string const& label, std::uint64_t& hash) {
    std::error_code ec;
    if (!fs::exists(root, ec) || ec) {
        hash = hashBytes(hash, "<missing>", 9);
        return true;
    }
    if (!regularDirectory(root)) return false;
    std::vector<fs::path> paths;
    fs::recursive_directory_iterator it(root, fs::directory_options::none, ec), end;
    if (ec) return false;
    for (; it != end; it.increment(ec)) {
        if (ec) return false;
        if (isLinkLike(it->path())) return false;
        if (it->is_regular_file(ec) && !ec) paths.push_back(it->path());
        else if (ec) return false;
    }
    std::sort(paths.begin(), paths.end());
    for (auto const& path : paths) {
        auto rel = label + "/" + fs::relative(path, root, ec).generic_string();
        if (ec) return false;
        hash = hashBytes(hash, rel.data(), rel.size());
        if (!hashFile(path, hash)) return false;
    }
    return true;
}

std::wstring quoteArg(std::wstring const& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        if (c == L'"') {
            out.append(slashes * 2 + 1, L'\\');
            out.push_back(L'"');
            slashes = 0;
            continue;
        }
        out.append(slashes, L'\\');
        slashes = 0;
        out.push_back(c);
    }
    out.append(slashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

fs::path compiledPath() {
    auto root = modRoot();
    return root.empty() ? fs::path{} : root / "cache" / "compiled";
}

bool removeOwnedPath(fs::path const& path, fs::path const& parent, std::wstring const& prefix) {
    if (path.empty() || !contained(parent, path)) return false;
    auto name = path.filename().wstring();
    if (name.rfind(prefix, 0) != 0) return false;
    std::error_code ec;
    fs::remove_all(path, ec);
    return !ec && !fs::exists(path, ec);
}
// Withdraw only a candidate that this run just published and that failed the
// post-publish strict check. This is never used to delete the pre-swap cache.
bool removeCacheOutput(fs::path const& output, fs::path const& cache, std::string const& cacheName) {
    if (output.parent_path() != cache || output.filename() != fs::path(cacheName) || isLinkLike(output))
        return false;
    std::error_code ec;
    fs::remove_all(output, ec);
    return !ec && !fs::exists(output, ec);
}

bool restoreCacheBackup(fs::path const& output, fs::path const& backup, fs::path const& cache,
                        std::string const& cacheName, bool hadBackup) {
    // Never remove the backup. If candidate withdrawal fails, both trees stay
    // in place for inspection instead of risking data loss.
    if (!removeCacheOutput(output, cache, cacheName)) return false;
    if (!hadBackup) return true;
    std::error_code ec;
    fs::rename(backup, output, ec);
    return !ec && regularDirectory(output);
}

bool copyRegularTree(fs::path const& src, fs::path const& dst, std::string* error = nullptr) {
    if (!regularDirectory(src)) {
        if (error) *error = "source is not a regular directory";
        return false;
    }
    std::error_code ec;
    fs::create_directories(dst, ec);
    if (ec || !regularDirectory(dst)) {
        if (error) *error = "cannot create destination directory";
        return false;
    }
    for (auto const& entry : fs::recursive_directory_iterator(src)) {
        if (isLinkLike(entry.path())) {
            if (error) *error = "link-like entry in compiled tree";
            return false;
        }
        auto rel = fs::relative(entry.path(), src, ec);
        if (ec || rel.empty() || *rel.begin() == "..") {
            if (error) *error = "unsafe compiled entry";
            return false;
        }
        auto target = dst / rel;
        if (entry.is_directory()) {
            fs::create_directories(target, ec);
            if (ec) {
                if (error) *error = "cannot copy directory";
                return false;
            }
        } else if (entry.is_regular_file()) {
            fs::create_directories(target.parent_path(), ec);
            if (ec) {
                if (error) *error = "cannot create target directory";
                return false;
            }
            fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                if (error) *error = "cannot copy compiled file";
                return false;
            }
        } else {
            if (error) *error = "unsupported compiled entry";
            return false;
        }
    }
    return true;
}

bool treesEqual(fs::path const& left, fs::path const& right) {
    std::error_code ec;
    if (!regularDirectory(left) || !regularDirectory(right)) return false;
    std::vector<fs::path> lpaths;
    std::vector<fs::path> rpaths;
    auto collect = [&](fs::path const& root, std::vector<fs::path>& out) {
        if (!regularDirectory(root)) return false;
        fs::recursive_directory_iterator it(root, fs::directory_options::none, ec), end;
        if (ec) return false;
        for (; it != end; it.increment(ec)) {
            if (ec || isLinkLike(it->path())) return false;
            out.push_back(fs::relative(it->path(), root, ec));
            if (ec) return false;
        }
        std::sort(out.begin(), out.end());
        return true;
    };
    if (!collect(left, lpaths) || !collect(right, rpaths) || lpaths != rpaths) return false;
    for (auto const& rel : lpaths) {
        auto a = left / rel;
        auto b = right / rel;
        auto as = fs::symlink_status(a, ec);
        if (ec) return false;
        auto bs = fs::symlink_status(b, ec);
        if (ec || as.type() != bs.type()) return false;
        if (fs::is_directory(as)) continue;
        if (!fs::is_regular_file(as)) return false;
        auto asz = fs::file_size(a, ec);
        if (ec) return false;
        auto bsz = fs::file_size(b, ec);
        if (ec || asz != bsz) return false;
        std::ifstream ia(a, std::ios::binary);
        std::ifstream ib(b, std::ios::binary);
        if (!ia || !ib) return false;
        std::array<char, 65536> ba{}, bb{};
        while (true) {
            ia.read(ba.data(), std::streamsize(ba.size()));
            ib.read(bb.data(), std::streamsize(bb.size()));
            if (ia.gcount() != ib.gcount()) return false;
            auto n = ia.gcount();
            if (n == 0) break;
            if (!std::equal(ba.begin(), ba.begin() + n, bb.begin())) return false;
        }
        if (!ia.eof() || !ib.eof()) return false;
    }
    return true;
}

bool readManifest(fs::path const& path, std::string& uuid, Json& version) {
    std::string text;
    if (!readText(path, text)) return false;
    Json doc;
    if (!parseJsonText(text, doc) || !doc.is_object()) return false;
    auto header = doc.find("header");
    if (header == doc.end() || !header->is_object()) return false;
    auto u = header->find("uuid");
    auto v = header->find("version");
    if (u == header->end() || !u->is_string() || v == header->end() || !v->is_array()) return false;
    uuid = u->get<std::string>();
    version = *v;
    if (uuid.empty() || version.empty()) return false;
    for (auto const& part : version)
        if (!part.is_number_integer()) return false;
    return true;
}

bool validateCompiled(fs::path const& dir, std::string* error = nullptr) {
    auto fail = [&](std::string message) {
        if (error) *error = std::move(message);
        return false;
    };
    if (!regularDirectory(dir)) return fail("compiled directory missing");
    std::error_code ec;
    for (auto const& name : {"registry.json", "behavior_pack", "resource_pack"}) {
        if (!fs::exists(dir / name, ec) || ec) return fail(std::string("compiled output missing ") + name);
    }
    if (!regularFile(dir / "registry.json") || !regularDirectory(dir / "behavior_pack") ||
        !regularDirectory(dir / "resource_pack"))
        return fail("compiled output contains link-like or invalid entries");
    for (auto const& [label, root] : {std::pair{"behavior_pack", dir / "behavior_pack"},
                                      std::pair{"resource_pack", dir / "resource_pack"}}) {
        std::string uuid;
        Json version;
        if (!readManifest(root / "manifest.json", uuid, version))
            return fail(std::string(label) + "/manifest.json is invalid");
    }
    // Use the runtime registry reader as the single strict acceptance gate.
    // This must succeed before a cache tree is published or deployed.
    ::bt::pack::Catalog catalog;
    std::string registryError;
    if (!::bt::pack::loadFile(dir / "registry.json", catalog, &registryError))
        return fail("compiled registry rejected: " +
                    (registryError.empty() ? std::string("pack::loadFile failed") : registryError));
    ::bt::Settings::Data snapshot;
    if (!::bt::pack::write(catalog, snapshot) || snapshot.catalog.empty() ||
        snapshot.catalog.size() > ::bt::Settings::MaxCatalogBytes)
        return fail("compiled registry cannot be serialized as a Settings snapshot within 256 KiB");
    ::bt::pack::Catalog roundTrip;
    std::string snapshotError;
    if (!::bt::pack::read(snapshot, roundTrip, &snapshotError))
        return fail("compiled registry Settings snapshot is invalid: " +
                    (snapshotError.empty() ? std::string("pack::read failed") : snapshotError));
    return true;
}

bool computeInputStamp(fs::path const& root, std::uint64_t& hash) {
    hash = 14695981039346656037ull;
    auto addText = [&](std::string_view text) { hash = hashBytes(hash, text.data(), text.size()); };
    addText("bt-host-input-v1");
    for (auto const& [label, path] : {
             std::pair{"packs", root / "packs"},
             std::pair{"base_bp", root / "base" / "behavior_pack"},
             std::pair{"base_rp", root / "base" / "resource_pack"},
         }) {
        addText(label);
        if (!hashTree(path, label, hash)) return false;
    }
    for (auto const& [label, path] : {
             std::pair{"config", root / "config" / "packs.json"},
             std::pair{"tool", root / "btpack.exe"},
         }) {
        addText(label);
        std::error_code ec;
        if (!fs::exists(path, ec) || ec) {
            addText("<missing>");
            continue;
        }
        if (!regularFile(path) || !hashFile(path, hash)) return false;
    }
    return true;
}

bool runCompiler(fs::path const& root, fs::path const& output, std::string* error = nullptr) {
    auto exe = root / "btpack.exe";
    if (!regularFile(exe)) {
        if (error) *error = "MOD/btpack.exe is missing or not a regular file";
        return false;
    }
    auto cache = root / "cache";
    std::error_code ec;
    fs::create_directories(cache, ec);
    if (ec || !regularDirectory(cache)) {
        if (error) *error = "cannot create MOD/cache";
        return false;
    }
    auto logPath = cache / "compile.log";
    if (isLinkLike(logPath)) {
        if (error) *error = "cache/compile.log is link-like";
        return false;
    }

    std::wstring exeWide;
    std::wstring rootWide;
    std::wstring outputWide;
    if (!utf8ToWide(exe.string(), exeWide) || !utf8ToWide(root.string(), rootWide) ||
        !utf8ToWide(output.string(), outputWide)) {
        if (error) *error = "MOD path is not valid UTF-8";
        return false;
    }
    std::vector<std::wstring> args{exeWide, L"compile", L"--root", rootWide, L"--output", outputWide, L"--quiet"};
    std::wstring command;
    for (auto const& arg : args) {
        if (!command.empty()) command.push_back(L' ');
        command += quoteArg(arg);
    }

    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    auto openInherited = [&](fs::path const& path, DWORD access, DWORD disposition) -> HANDLE {
        return CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa,
                           disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
    };
    HANDLE log = openInherited(logPath, GENERIC_WRITE, CREATE_ALWAYS);
    HANDLE nullIn = openInherited(L"NUL", GENERIC_READ, OPEN_EXISTING);
    if (log == INVALID_HANDLE_VALUE || nullIn == INVALID_HANDLE_VALUE) {
        if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
        if (nullIn != INVALID_HANDLE_VALUE) CloseHandle(nullIn);
        if (error) *error = "cannot open compiler log handles";
        return false;
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = nullIn;
    startup.hStdOutput = log;
    startup.hStdError = log;
    PROCESS_INFORMATION process{};
    std::wstring mutableCommand = command;
    BOOL created = CreateProcessW(exeWide.c_str(), mutableCommand.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
                                  nullptr, rootWide.c_str(), &startup, &process);
    CloseHandle(nullIn);
    CloseHandle(log);
    if (!created) {
        if (error) *error = "cannot start btpack.exe";
        return false;
    }

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
            CloseHandle(job);
            job = nullptr;
        } else if (!AssignProcessToJobObject(job, process.hProcess)) {
            CloseHandle(job);
            job = nullptr;
        }
    }
    if (ResumeThread(process.hThread) == DWORD(-1)) TerminateProcess(process.hProcess, 1);
    DWORD wait = WaitForSingleObject(process.hProcess, kCompileTimeoutMs);
    bool timedOut = wait == WAIT_TIMEOUT;
    if (timedOut) {
        if (job) TerminateJobObject(job, ERROR_TIMEOUT);
        else TerminateProcess(process.hProcess, ERROR_TIMEOUT);
        WaitForSingleObject(process.hProcess, 5000);
    }
    DWORD exitCode = 1;
    if (!GetExitCodeProcess(process.hProcess, &exitCode)) exitCode = 1;
    if (job) CloseHandle(job);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (timedOut) {
        if (error) *error = "btpack.exe timed out";
        return false;
    }
    if (wait != WAIT_OBJECT_0 || exitCode != 0) {
        if (error) *error = "btpack.exe failed with exit code " + std::to_string(exitCode);
        return false;
    }
    return true;
}

bool compileIfNeeded(fs::path const& root, fs::path const& output, std::string const& cacheName) {
    std::string error;
    std::uint64_t stampHash = 0;
    if (!computeInputStamp(root, stampHash)) {
        logger().error("BT pack input scan failed: unsafe or unreadable input tree");
        return false;
    }
    auto cache = root / "cache";
    if (isLinkLike(cache)) {
        logger().error("BT pack cache directory is link-like");
        return false;
    }
    std::error_code ec;
    fs::create_directories(cache, ec);
    if (ec || !regularDirectory(cache)) {
        logger().error("BT pack cache directory is unavailable");
        return false;
    }
    auto backup = cache / ("." + cacheName + ".backup");
    auto ownedPrefix = L"." + std::wstring(cacheName.begin(), cacheName.end()) + L".";
    if (isLinkLike(output) || isLinkLike(backup)) {
        logger().error("BT pack {} cache path is link-like", cacheName);
        return false;
    }

    // Recover an interrupted cache swap before consulting the cache stamp.
    bool backupExists = fs::exists(backup, ec);
    if (ec) return false;
    if (backupExists) {
        if (!regularDirectory(backup)) {
            logger().error("BT pack {} cache backup is not a regular directory", cacheName);
            return false;
        }
        bool outputExists = fs::exists(output, ec);
        if (ec) return false;
        if (!outputExists) {
            fs::rename(backup, output, ec);
            if (ec) {
                logger().error("BT pack {} cache backup recovery failed", cacheName);
                return false;
            }
            logger().warn("BT pack {} interrupted cache swap recovered", cacheName);
        } else {
            // Preserve both trees. An unexpected output path must never cause
            // automatic deletion of the last known complete cache backup.
            logger().error("BT pack {} cache and backup both exist; manual recovery required", cacheName);
            return false;
        }
    }

    auto stampText = std::to_string(stampHash) + "\n";
    auto stampPath = cache / (cacheName + ".inputs");
    if (isLinkLike(stampPath)) {
        logger().error("BT pack {} input stamp is link-like", cacheName);
        return false;
    }
    std::string savedStamp;
    bool hadStamp = readText(stampPath, savedStamp, 128);
    bool existingValid = validateCompiled(output, &error);
    if (existingValid && hadStamp && savedStamp == stampText) return true;

    std::uint64_t nonce = std::uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
    fs::path stage;
    for (int attempt = 0; attempt < 16; ++attempt, ++nonce) {
        auto candidate = cache / ("." + cacheName + ".stage-" + std::to_string(GetCurrentProcessId()) + "-" +
                                  std::to_string(nonce));
        std::error_code existsError;
        bool exists = fs::exists(candidate, existsError);
        if (!existsError && !exists) {
            stage = std::move(candidate);
            break;
        }
    }
    if (stage.empty()) {
        logger().error("BT pack {} cannot allocate a unique staging directory", cacheName);
        return false;
    }

    bool ran = runCompiler(root, stage, &error);
    bool stagedValid = ran && validateCompiled(stage, &error);
    if (!stagedValid) {
        logger().error("BT pack {} compile rejected before cache replacement: {}", cacheName,
                       error.empty() ? "pack::loadFile or output validation failed" : error);
        removeOwnedPath(stage, cache, ownedPrefix);
        return false;
    }

    bool outputPresent = fs::exists(output, ec);
    if (ec || isLinkLike(output)) {
        removeOwnedPath(stage, cache, ownedPrefix);
        logger().error("BT pack {} output path cannot be replaced safely", cacheName);
        return false;
    }
    bool hadBackup = false;
    if (outputPresent) {
        if (!regularDirectory(output)) {
            removeOwnedPath(stage, cache, ownedPrefix);
            logger().error("BT pack {} output is not a regular directory", cacheName);
            return false;
        }
        // Same-volume directory move preserves the complete old cache without
        // copying or partially deleting it.
        fs::rename(output, backup, ec);
        if (ec) {
            removeOwnedPath(stage, cache, ownedPrefix);
            logger().error("BT pack {} previous cache could not be moved to backup", cacheName);
            return false;
        }
        hadBackup = true;
    }

    ec.clear();
    fs::rename(stage, output, ec);
    if (ec) {
        std::error_code inspectError;
        bool outputAppeared = fs::exists(output, inspectError);
        if (inspectError || outputAppeared) {
            // Never delete an unexpected output tree or the only complete
            // backup. Leave both intact for inspection/manual recovery.
            removeOwnedPath(stage, cache, ownedPrefix);
            logger().error("BT pack {} cache publish left unexpected output; backup preserved", cacheName);
            return false;
        }
        bool restored = !hadBackup;
        if (hadBackup) {
            std::error_code restoreError;
            fs::rename(backup, output, restoreError);
            restored = !restoreError && regularDirectory(output);
        }
        removeOwnedPath(stage, cache, ownedPrefix);
        logger().error("BT pack {} cache publish failed{}", cacheName,
                       restored ? "" : "; previous cache backup preserved");
        return false;
    }
    if (!validateCompiled(output, &error)) {
        logger().error("BT pack {} published cache failed strict validation: {}", cacheName, error);
        if (restoreCacheBackup(output, backup, cache, cacheName, hadBackup))
            logger().warn("BT pack previous {} result restored", cacheName);
        else
            logger().error("BT pack previous {} result restore failed; backup preserved", cacheName);
        return false;
    }
    if (hadBackup && !removeOwnedPath(backup, cache, ownedPrefix)) {
        logger().error("BT pack {} previous cache backup could not be removed; preserved", cacheName);
        return false;
    }
    if (!atomicWriteText(stampPath, stampText, &error)) {
        logger().warn("BT pack {} compiled but input stamp could not be saved: {}", cacheName, error);
    }
    return true;
}

std::string trim(std::string value) {
    auto notSpace = [](unsigned char c) { return c != ' ' && c != '\t' && c != '\r' && c != '\n'; };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
    value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
    return value;
}

std::optional<fs::path> findServerRoot(fs::path const& modRoot) {
    std::vector<fs::path> candidates;
    std::error_code ec;
    auto cwd = fs::current_path(ec);
    if (!ec) candidates.push_back(cwd);
    std::array<wchar_t, 32768> exe{};
    auto length = GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size()));
    if (length > 0 && length < exe.size()) candidates.emplace_back(fs::path(exe.data()).parent_path());
    auto parent = modRoot.parent_path();
    if (parent.filename() == L"mods") candidates.push_back(parent.parent_path());
    candidates.push_back(parent);
    candidates.push_back(modRoot);
    std::set<fs::path> seen;
    for (auto candidate : candidates) {
        if (candidate.empty()) continue;
        auto normalized = fs::absolute(candidate, ec).lexically_normal();
        if (ec || !seen.insert(normalized).second) continue;
        if (regularFile(normalized / "server.properties")) return normalized;
    }
    return std::nullopt;
}

bool validLevelName(std::string const& name) {
    if (name.empty() || name.size() > 200 || name == "." || name == "..") return false;
    if (!name.empty() && (name.back() == '.' || name.back() == ' ')) return false;
    for (unsigned char c : name) {
        if (c < 0x20 || c == '/' || c == '\\' || c == ':') return false;
    }
    return true;
}

bool resolveDedicatedWorld(fs::path const& modRoot, fs::path& world, std::string* error = nullptr) {
    auto fail = [&](std::string message) {
        if (error) *error = std::move(message);
        return false;
    };
    auto runtime = findServerRoot(modRoot);
    if (!runtime) return fail("cannot locate server.properties");
    std::string text;
    if (!readText(*runtime / "server.properties", text, 1024u * 1024u)) return fail("cannot read server.properties");
    std::string level = "Bedrock level";
    std::stringstream stream(text);
    std::string line;
    bool first = true;
    while (std::getline(stream, line)) {
        if (first && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF)
            line.erase(0, 3);
        first = false;
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == '!') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        if (trim(line.substr(0, eq)) == "level-name") {
            level = trim(line.substr(eq + 1));
            break;
        }
    }
    if (!validLevelName(level)) return fail("server.properties level-name is unsafe");
    std::error_code pathError;
    auto worlds = fs::absolute(*runtime / "worlds", pathError).lexically_normal();
    if (pathError) return fail("cannot resolve worlds directory");
    std::wstring wideLevel;
    if (!utf8ToWide(level, wideLevel)) return fail("level-name is not valid UTF-8");
    auto candidate = fs::absolute(worlds / wideLevel, pathError).lexically_normal();
    if (pathError) return fail("cannot resolve level directory");
    if (!contained(worlds, candidate) || candidate.parent_path() != worlds || isLinkLike(worlds) || isLinkLike(candidate))
        return fail("level path escapes or uses a link");
    world = candidate;
    return true;
}

#ifndef BT_CLIENT
bool deploymentRoot(fs::path const& modRoot, fs::path& root, std::string* error = nullptr) {
    return resolveDedicatedWorld(modRoot, root, error);
}
#else
bool deploymentRoot(fs::path const& modRoot, fs::path& root, std::string* error = nullptr) {
    root = modRoot;
    (void)error;
    return true;
}
#endif

bool ensureSafeDirectory(fs::path const& path, fs::path const& boundary, std::string* error = nullptr) {
    if (!contained(boundary, path) || isLinkLike(path)) {
        if (error) *error = "unsafe directory path";
        return false;
    }
    std::error_code ec;
    fs::create_directories(path, ec);
    if (ec || !regularDirectory(path)) {
        if (error) *error = "cannot create directory";
        return false;
    }
    return true;
}

bool removeOwnedTarget(fs::path const& target, fs::path const& packRoot) {
    if (target.filename() != "BedrockThrow" || target.parent_path() != packRoot || isLinkLike(target)) return false;
    std::error_code ec;
    fs::remove_all(target, ec);
    return !ec && !fs::exists(target, ec);
}

struct PackUpdate {
    fs::path source, target, stage, backup;
    bool changed = false;
    bool applied = false;
    bool hadTarget = false;
    bool backedUp = false;
};

struct ManifestUpdate {
    fs::path path;
    bool existed = false;
    bool changed = false;
    bool written = false;
    std::vector<char> oldBytes;
    std::string newText;
};

fs::path backupPathFor(fs::path const& path) { return fs::path(path.native() + L".bak"); }

bool upsertWorldPack(Json& document, std::string const& uuid, Json const& version, std::string* error = nullptr) {
    if (!document.is_array()) {
        if (error) *error = "world pack index must be a JSON array";
        return false;
    }
    bool found = false;
    for (auto& entry : document) {
        if (!entry.is_object()) continue;
        auto id = entry.find("pack_id");
        if (id != entry.end() && id->is_string() && id->get<std::string>() == uuid) {
            entry["version"] = version;
            found = true;
        }
    }
    if (!found) document.push_back(Json{{"pack_id", uuid}, {"version", version}});
    return true;
}

bool loadManifestUpdate(fs::path const& path, std::string const& uuid, Json const& version, ManifestUpdate& update,
                        std::string* error = nullptr) {
    update = {};
    update.path = path;
    std::error_code ec;
    Json old = Json::array();
    if (fs::exists(path, ec) && !ec) {
        update.existed = true;
        std::string text;
        if (!readText(path, text)) {
            if (error) *error = "cannot read existing world pack index";
            return false;
        }
        if (!parseJsonText(text, old) || !old.is_array()) {
            if (error) *error = "existing world pack index is not a JSON array";
            return false;
        }
        update.oldBytes.assign(text.begin(), text.end());
    } else if (ec) {
        if (error) *error = "cannot inspect world pack index";
        return false;
    }
    Json next = old;
    if (!upsertWorldPack(next, uuid, version, error)) return false;
    update.changed = next != old;
    update.newText = jsonText(next);
    return true;
}

bool preparePackUpdate(fs::path const& source, fs::path const& target, PackUpdate& update, std::uint64_t nonce,
                       std::string* error = nullptr) {
    update = {};
    update.source = source;
    update.target = target;
    auto parent = target.parent_path();
    if (!ensureSafeDirectory(parent, parent.parent_path(), error)) return false;
    std::error_code ec;
    if (fs::exists(target, ec)) {
        if (!regularDirectory(target)) {
            if (error) *error = "foreign pack target is not a regular directory";
            return false;
        }
        update.hadTarget = true;
        if (treesEqual(source, target)) return true;
    } else if (ec) {
        if (error) *error = "cannot inspect deployed pack";
        return false;
    }
    update.changed = true;
    auto suffix = std::to_string(GetCurrentProcessId()) + "-" + std::to_string(nonce);
    update.stage = parent / (L".BedrockThrow.stage." + std::wstring(suffix.begin(), suffix.end()));
    update.backup = parent / (L".BedrockThrow.prev." + std::wstring(suffix.begin(), suffix.end()));
    if (!copyRegularTree(source, update.stage, error)) return false;
    if (!treesEqual(source, update.stage)) {
        if (error) *error = "staged pack verification failed";
        return false;
    }
    return true;
}

bool applyPackUpdate(PackUpdate& update, std::string* error = nullptr) {
    if (!update.changed) return true;
    std::error_code ec;
    if (update.hadTarget) {
        fs::rename(update.target, update.backup, ec);
        if (ec) {
            if (error) *error = "cannot move previous pack to backup";
            return false;
        }
        update.backedUp = true;
    }
    fs::rename(update.stage, update.target, ec);
    if (ec) {
        std::string detail = "cannot publish staged pack";
        if (update.backedUp) {
            std::error_code inspect;
            bool unexpectedTarget = fs::exists(update.target, inspect);
            if (!inspect && !unexpectedTarget) {
                std::error_code restore;
                fs::rename(update.backup, update.target, restore);
                if (restore) detail += "; previous pack restore failed";
                else update.backedUp = false;
            } else {
                detail += "; unexpected target left intact with backup preserved";
            }
        }
        if (error) *error = std::move(detail);
        return false;
    }
    update.applied = true;
    if (!treesEqual(update.source, update.target)) {
        if (error) *error = "deployed pack verification failed";
        return false;
    }
    return true;
}

bool rollbackPackUpdate(PackUpdate& update) {
    std::error_code ec;
    auto parent = update.target.parent_path();
    bool ok = true;
    if (update.applied) {
        bool removed = removeOwnedTarget(update.target, parent);
        if (!removed) ok = false;
        update.applied = false;
        if (update.backedUp && removed) {
            fs::rename(update.backup, update.target, ec);
            if (ec) ok = false;
            else update.backedUp = false;
        }
    } else if (update.backedUp) {
        // With no pack of our own published, an existing target is unexpected.
        // Preserve both the target and the complete backup for manual recovery.
        bool targetExists = fs::exists(update.target, ec);
        if (ec || targetExists || !update.hadTarget) {
            ok = false;
        } else {
            bool backupExists = fs::exists(update.backup, ec);
            if (ec || !backupExists) {
                ok = false;
            } else {
                fs::rename(update.backup, update.target, ec);
                if (ec) ok = false;
                else update.backedUp = false;
            }
        }
    }
    if (!update.stage.empty() && fs::exists(update.stage, ec))
        if (!removeOwnedPath(update.stage, parent, L".BedrockThrow.stage.")) ok = false;
    return ok;
}

bool rollbackPackUpdates(std::array<PackUpdate, 2>& packs) {
    bool ok = true;
    for (auto& pack : packs)
        if (!rollbackPackUpdate(pack)) ok = false;
    return ok;
}

void cleanupPackUpdate(PackUpdate& update) {
    if (update.changed && update.applied && update.hadTarget)
        removeOwnedPath(update.backup, update.target.parent_path(), L".BedrockThrow.prev.");
}

bool restoreManifestUpdate(ManifestUpdate const& manifest) {
    std::error_code ec;
    if (manifest.existed) {
        return atomicWriteText(manifest.path, std::string(manifest.oldBytes.begin(), manifest.oldBytes.end()));
    }
    fs::remove(manifest.path, ec);
    if (!ec) return true;
    return !fs::exists(manifest.path, ec);
}

bool deployCompiled(fs::path const& compiledDir, fs::path const& modRoot) {
    std::string error;
    if (!validateCompiled(compiledDir, &error)) {
        logger().error("BT pack deployment rejected before world changes: {}", error);
        return false;
    }
    fs::path deployRoot;
    if (!deploymentRoot(modRoot, deployRoot, &error)) {
        logger().error("BT pack deploy root failed: {}", error);
        return false;
    }
    if (!regularDirectory(deployRoot)) {
        logger().error("BT pack world directory does not exist: {}", deployRoot.string());
        return false;
    }
    auto bpRoot = deployRoot / "behavior_packs";
    auto rpRoot = deployRoot / "resource_packs";
    if (!ensureSafeDirectory(bpRoot, deployRoot, &error) || !ensureSafeDirectory(rpRoot, deployRoot, &error)) {
        logger().error("BT pack world pack directories failed: {}", error);
        return false;
    }

    std::string bpUuid, rpUuid;
    Json bpVersion, rpVersion;
    if (!readManifest(compiledDir / "behavior_pack/manifest.json", bpUuid, bpVersion) ||
        !readManifest(compiledDir / "resource_pack/manifest.json", rpUuid, rpVersion)) {
        logger().error("BT pack compiled manifests are invalid");
        return false;
    }
    std::uint64_t nonce = std::uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
    std::array<PackUpdate, 2> packs;
    std::array<ManifestUpdate, 2> manifests;
    bool ok = preparePackUpdate(compiledDir / "behavior_pack", bpRoot / "BedrockThrow", packs[0], nonce, &error) &&
              preparePackUpdate(compiledDir / "resource_pack", rpRoot / "BedrockThrow", packs[1], nonce + 1, &error) &&
              loadManifestUpdate(deployRoot / "world_behavior_packs.json", bpUuid, bpVersion, manifests[0], &error) &&
              loadManifestUpdate(deployRoot / "world_resource_packs.json", rpUuid, rpVersion, manifests[1], &error);
    if (!ok) {
        logger().error("BT pack deployment preparation failed: {}", error.empty() ? "unknown error" : error);
        if (!rollbackPackUpdates(packs)) logger().error("BT pack staged deployment rollback failed");
        return false;
    }

    // Keep a visible .bak of the previous world pack index before changing it.
    for (auto& manifest : manifests) {
        if (!manifest.changed || !manifest.existed) continue;
        if (isLinkLike(backupPathFor(manifest.path)) ||
            !atomicWriteBytes(backupPathFor(manifest.path), manifest.oldBytes.data(), manifest.oldBytes.size(), &error)) {
            logger().error("BT pack manifest backup failed: {}", error);
            if (!rollbackPackUpdates(packs)) logger().error("BT pack deployment rollback failed");
            return false;
        }
    }

    for (auto& pack : packs) {
        if (!applyPackUpdate(pack, &error)) {
            logger().error("BT pack deployment failed: {}", error);
            if (!rollbackPackUpdates(packs)) logger().error("BT pack deployment rollback failed");
            return false;
        }
    }
    for (auto& manifest : manifests) {
        if (!manifest.changed) continue;
        if (!atomicWriteText(manifest.path, manifest.newText, &error)) {
            logger().error("BT pack world index update failed: {}", error);
            for (auto& manifest2 : manifests) {
                if (!manifest2.written) continue;
                if (restoreManifestUpdate(manifest2)) manifest2.written = false;
                else logger().error("BT pack world index rollback failed");
            }
            if (!rollbackPackUpdates(packs)) logger().error("BT pack deployment rollback failed");
            return false;
        }
        manifest.written = true;
    }
    for (auto& pack : packs) cleanupPackUpdate(pack);
    return true;
}

std::mutex hostApiMutex;

} // namespace

fs::path root() { return modRoot(); }

fs::path compiled() { return compiledPath(); }

bool prepare() {
    std::lock_guard lock(hostApiMutex);
    auto mod = modRoot();
    if (mod.empty() || !regularDirectory(mod)) {
        if (ll::mod::NativeMod::current()) logger().error("BT pack MOD directory is unavailable");
        return false;
    }
    if (!regularDirectory(mod / "packs")) {
        logger().error("BT pack MOD/packs directory is missing");
        return false;
    }
    auto output = mod / "cache" / "compiled";
    if (!compileIfNeeded(mod, output, "compiled")) return false;
    return deployCompiled(output, mod);
}

bool validate() {
    std::lock_guard lock(hostApiMutex);
    auto mod = modRoot();
    if (mod.empty() || !regularDirectory(mod) || !regularDirectory(mod / "packs")) return false;
    auto preview = mod / "cache" / "preview";
    // Preview compilation is intentionally isolated from compiled cache and
    // deployment. It must never modify the active world pack directories.
    return compileIfNeeded(mod, preview, "preview");
}

bool sameResources() {
    std::lock_guard lock(hostApiMutex);
    auto mod = modRoot();
    if (mod.empty() || !regularDirectory(mod)) return false;
    auto preview = mod / "cache" / "preview";
    auto compiledDir = mod / "cache" / "compiled";
    std::string error;
    if (!validateCompiled(preview, &error) || !validateCompiled(compiledDir, &error)) return false;
    return treesEqual(preview / "behavior_pack", compiledDir / "behavior_pack") &&
           treesEqual(preview / "resource_pack", compiledDir / "resource_pack");
}

bool setEnabled(std::string const& id, bool enabled) {
    std::lock_guard lock(hostApiMutex);
    if (id.empty() || id.size() > 32) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(id[i]);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9' && i > 0) || (c == '_' && i > 0))) return false;
    }
    if (id == "default" && !enabled) return false; // official pack cannot be disabled
    auto mod = modRoot();
    if (mod.empty() || !regularDirectory(mod)) return false;
    auto configDir = mod / "config";
    std::string error;
    if (!ensureSafeDirectory(configDir, mod, &error)) return false;
    auto path = configDir / "packs.json";
    Json doc = Json::object();
    std::string oldText;
    bool existed = false;
    std::error_code ec;
    if (fs::exists(path, ec) && !ec) {
        existed = true;
        if (isLinkLike(path) || !readText(path, oldText, kMaxConfigBytes)) return false;
        if (!parseJsonText(oldText, doc) || !doc.is_object()) return false;
        oldText = jsonText(doc);
    } else if (ec) {
        return false;
    }

    auto readStrings = [&](char const* key, std::vector<std::string>& out) {
        out.clear();
        auto it = doc.find(key);
        if (it == doc.end()) return true;
        if (!it->is_array()) return false;
        for (auto const& value : *it) {
            if (!value.is_string()) return false;
            out.push_back(value.get<std::string>());
        }
        return true;
    };
    std::vector<std::string> disabled, order;
    if (!readStrings("disabled", disabled) || !readStrings("order", order)) return false;
    bool changed = false;
    if (order.empty()) {
        order.push_back("default");
        changed = true;
    }
    if (std::find(order.begin(), order.end(), id) == order.end()) {
        order.push_back(id);
        changed = true;
    }
    auto found = std::find(disabled.begin(), disabled.end(), id);
    if (enabled) {
        if (found != disabled.end()) {
            disabled.erase(std::remove_if(disabled.begin(), disabled.end(), [&](std::string const& value) { return value == id; }),
                           disabled.end());
            changed = true;
        }
    } else {
        if (found == disabled.end()) {
            disabled.push_back(id);
            changed = true;
        }
    }
    if (!changed) return false;
    // Reject duplicate/malformed entries by normalizing before persisting.
    std::sort(disabled.begin(), disabled.end());
    disabled.erase(std::unique(disabled.begin(), disabled.end()), disabled.end());
    doc["disabled"] = disabled;
    doc["order"] = order;
    auto nextText = jsonText(doc);
    if (existed && nextText == oldText) return false;
    return atomicWriteText(path, nextText, &error);
}

bool rescan() {
    std::lock_guard lock(hostApiMutex);
    auto mod = modRoot();
    if (mod.empty() || !regularDirectory(mod) || !regularDirectory(mod / "packs")) return false;
    std::error_code ec;
    for (auto const& name : {"compiled.inputs", "preview.inputs"}) {
        auto stamp = mod / "cache" / name;
        if (fs::exists(stamp, ec) && !ec) {
            if (isLinkLike(stamp)) return false;
            fs::remove(stamp, ec);
            if (ec) return false;
        } else if (ec) {
            return false;
        }
    }
    // The next validate()/prepare() rescans packs/config. Current world stays untouched.
    return true;
}

} // namespace bt::host