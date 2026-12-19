#include "nix-tree/StorePath.h"

#include "nix-tree/Progress.h"
#include "nix-tree/Timing.h"

#include <nlohmann/json.hpp>

#include <array>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <poll.h>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace nix_tree {

namespace fs = std::filesystem;
using json = nlohmann::json;

// ---- NixStore --------------------------------------------------------------

std::string NixStore::withSep() const {
  if (is_default) return "/nix/store/";
  std::string d = dir;
  if (d.empty() || d.back() != '/') d.push_back('/');
  return d;
}

static NixStore mkNixStore(const std::string& dir) {
  NixStore ns;
  std::string d = dir;
  if (!d.empty() && d.back() == '/') d.pop_back();
  if (d == "/nix/store") {
    ns.is_default = true;
  } else {
    ns.is_default = false;
    ns.dir = d;
  }
  return ns;
}

// ---- StoreName helpers -----------------------------------------------------

std::optional<StoreName> mkStoreName(const NixStore& ns,
                                     const std::string& path) {
  const std::string prefix = ns.withSep();
  if (path.rfind(prefix, 0) != 0) return std::nullopt;
  std::string_view rest(path.data() + prefix.size(),
                        path.size() - prefix.size());
  // First path component (up to '/' or end).
  std::string_view::size_type slash = rest.find('/');
  std::string_view comp =
      slash == std::string_view::npos ? rest : rest.substr(0, slash);
  if (comp.empty()) return std::nullopt;
  StoreName sn;
  sn.ns = ns;
  sn.name = std::string(comp);
  return sn;
}

std::string storeNameToText(const StoreName& sn) { return sn.name; }

std::string storeNameToPath(const StoreName& sn) {
  return sn.ns.withSep() + sn.name;
}

std::pair<std::string, std::string>
storeNameToSplitShortText(const StoreName& sn) {
  const std::string& t = sn.name;
  auto dash = t.find('-');
  if (dash == std::string::npos) return {t, ""};
  // hash + '-' , rest
  return {t.substr(0, dash + 1), t.substr(dash + 1)};
}

std::string storeNameToShortText(const StoreName& sn) {
  return storeNameToSplitShortText(sn).second;
}

std::string storeNameToShortTextWithDisambiguation(int n,
                                                   const StoreName& sn) {
  if (n == 0) return storeNameToShortText(sn);
  auto [f, s] = storeNameToSplitShortText(sn);
  if (n >= (int)f.size()) return f + "...-" + s;
  return f.substr(0, n) + "...-" + s;
}

// ---- process execution -----------------------------------------------------

namespace {
struct Pipe {
  int rd = -1;
  int wr = -1;
  bool open() { return ::pipe(this->fds()) == 0; }
  int* fds() { return &rd; }
  void closeRd() { if (rd != -1) { ::close(rd); rd = -1; } }
  void closeWr() { if (wr != -1) { ::close(wr); wr = -1; } }
  void closeAll() { closeRd(); closeWr(); }
};
}  // namespace

// Run a program capturing stdout. Spawns the child directly with fork/execvp
// (no shell, no temp files); stderr is captured to memory and included in the
// exception message on failure but never mixed into stdout, so JSON parsing is
// unaffected by nix warnings on stderr.
static std::string readProcess(const std::string& prog,
                               const std::vector<std::string>& args) {
  Pipe outPipe, errPipe;
  if (!outPipe.open() || !errPipe.open())
    throw std::runtime_error("pipe failed for: " + prog);

  pid_t pid = fork();
  if (pid < 0) {
    outPipe.closeAll();
    errPipe.closeAll();
    throw std::runtime_error("fork failed for: " + prog);
  }

  if (pid == 0) {
    // child
    ::dup2(outPipe.wr, STDOUT_FILENO);
    ::dup2(errPipe.wr, STDERR_FILENO);
    outPipe.closeAll();
    errPipe.closeAll();
    std::vector<char*> argv;
    argv.reserve(args.size() + 2);
    argv.push_back(const_cast<char*>(prog.c_str()));
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    execvp(prog.c_str(), argv.data());
    std::fprintf(stderr, "exec failed: %s: %s\n", prog.c_str(),
                 std::strerror(errno));
    _exit(127);
  }

  // parent
  outPipe.closeWr();
  errPipe.closeWr();

  std::string out, err;
  std::array<char, 8192> buf{};
  std::vector<pollfd> pfds;
  auto buildPoll = [&] {
    pfds.clear();
    if (outPipe.rd != -1) pfds.push_back({outPipe.rd, POLLIN, 0});
    if (errPipe.rd != -1) pfds.push_back({errPipe.rd, POLLIN, 0});
  };
  buildPoll();
  while (!pfds.empty()) {
    int n = ::poll(pfds.data(), pfds.size(), -1);
    if (n < 0) {
      if (errno == EINTR) continue;
      break;
    }
    for (auto& pfd : pfds) {
      if (!(pfd.revents & (POLLIN | POLLHUP | POLLERR))) continue;
      ssize_t r = ::read(pfd.fd, buf.data(), buf.size());
      if (r > 0) {
        if (pfd.fd == outPipe.rd) out.append(buf.data(), r);
        else err.append(buf.data(), r);
      } else {
        if (pfd.fd == outPipe.rd) outPipe.closeRd();
        else errPipe.closeRd();
      }
    }
    buildPoll();
  }

  int status = 0;
  while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  outPipe.closeAll();
  errPipe.closeAll();

  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    std::string msg = "command failed: " + prog;
    if (!out.empty()) msg += "\nstdout: " + out;
    if (!err.empty()) msg += "\nstderr: " + err;
    throw std::runtime_error(msg);
  }
  return out;
}

// ---- nix version detection -------------------------------------------------

enum class NixVersion { Older = 0, Nix2_4 = 1, Newer = 2, Unknown = 3 };

static bool operator>=(NixVersion a, NixVersion b) {
  return static_cast<int>(a) >= static_cast<int>(b);
}
static bool operator<(NixVersion a, NixVersion b) {
  return static_cast<int>(a) < static_cast<int>(b);
}

static NixVersion getNixVersion() {
  std::string out;
  try {
    out = readProcess("nix", {"--version"});
  } catch (...) {
    return NixVersion::Unknown;
  }
  // e.g. "nix (Nix) 2.5.1" or "nix (Nix) 2.6.0pre20211217_6e6e998"
  // take last space-delimited token, parse major.minor.
  std::istringstream iss(out);
  std::string tok, last;
  while (iss >> tok) last = tok;
  auto dot = last.find('.');
  if (dot == std::string::npos) return NixVersion::Unknown;
  std::string maj = last.substr(0, dot);
  std::string rest = last.substr(dot + 1);
  auto dot2 = rest.find('.');
  std::string min = dot2 == std::string::npos ? rest : rest.substr(0, dot2);
  try {
    long ma = std::stol(maj);
    long mi = std::stol(min);
    if (ma < 2 || (ma == 2 && mi < 4)) return NixVersion::Older;
    if (ma == 2 && mi == 4) return NixVersion::Nix2_4;
    return NixVersion::Newer;
  } catch (...) {
    return NixVersion::Unknown;
  }
}

// ---- store dir -------------------------------------------------------------

static NixStore getStoreDir(const std::optional<std::string>& storeURL) {
  std::vector<std::string> args = {"--eval", "--expr",
                                   "(builtins.storeDir)", "--json"};
  if (storeURL) {
    args.push_back("--option");
    args.push_back("store");
    args.push_back(*storeURL);
  }
  std::string out = readProcess("nix-instantiate", args);
  // output is a JSON-encoded string like: "/nix/store"
  auto j = json::parse(out);
  std::string dir = j.get<std::string>();
  return mkNixStore(dir);
}

// ---- path-info parsing -----------------------------------------------------

struct RawPathInfo {
  std::string path;
  long long narSize = 0;
  std::vector<std::string> references;
  std::vector<NixPathSignature> signatures;
};

static NixPathSignature parseSignature(const std::string& s) {
  auto colon = s.find(':');
  if (colon == std::string::npos || colon == 0 || colon + 1 >= s.size())
    throw std::runtime_error("Expecting a string in the form 'key:sig': " + s);
  NixPathSignature sig;
  sig.keyName = s.substr(0, colon);
  sig.signature = s.substr(colon + 1);
  return sig;
}

// nix <=2.18: a JSON object per path with a "path" field.
static RawPathInfo parseInfo2_18(const json& obj) {
  RawPathInfo info;
  info.path = obj.at("path").get<std::string>();
  info.narSize = obj.at("narSize").get<long long>();
  for (auto& r : obj.at("references")) info.references.push_back(r.get<std::string>());
  if (obj.contains("signatures")) {
    for (auto& s : obj.at("signatures"))
      info.signatures.push_back(parseSignature(s.get<std::string>()));
  }
  return info;
}

// nix >=2.19: top-level object maps path -> info|null.
static RawPathInfo parseInfo2_19(const std::string& path, const json& obj) {
  RawPathInfo info;
  info.path = path;
  info.narSize = obj.at("narSize").get<long long>();
  for (auto& r : obj.at("references")) info.references.push_back(r.get<std::string>());
  if (obj.contains("signatures")) {
    for (auto& s : obj.at("signatures"))
      info.signatures.push_back(parseSignature(s.get<std::string>()));
  }
  return info;
}

struct PathInfoOptions {
  bool isRecursive = false;
  bool isDerivation = false;
  bool isImpure = false;
  // Flake references and --file need the feature gate. Plain store paths do
  // not, so the common path can avoid both version detection and this flag.
  bool needsExperimentalFeatures = true;
  std::optional<std::string> storeURL;
  std::optional<std::string> file;
};

static std::vector<StorePath<Unit>>
getPathInfo(const NixStore& nixStore, NixVersion nixVersion,
            const PathInfoOptions& opts,
            const std::vector<Installable>& installables) {
  std::vector<std::string> args = {"path-info", "--json"};
  if (opts.isImpure) args.push_back("--impure");
  if (opts.isRecursive) args.push_back("--recursive");
  bool supportsDerivation = nixVersion >= NixVersion::Nix2_4;
  if (opts.isDerivation && supportsDerivation) args.push_back("--derivation");
  if (opts.storeURL) {
    args.push_back("--store");
    args.push_back(*opts.storeURL);
  }
  if (opts.file) {
    args.push_back("--file");
    args.push_back(*opts.file);
  }
  if (supportsDerivation && opts.needsExperimentalFeatures) {
    args.push_back("--extra-experimental-features");
    args.push_back("nix-command flakes");
  }
  for (const auto& i : installables) args.push_back(i.text);

  std::string out = readProcess("nix", args);
  auto j = json::parse(out);

  std::vector<RawPathInfo> infos;
  if (j.is_array()) {
    for (auto& el : j) {
      if (el.is_object() && el.contains("valid") && !el["valid"].get<bool>()) {
        throw std::runtime_error(
            "Invalid path: " + el.value("path", std::string{}) +
            ". Make sure that it is built, or pass '--derivation' if you want "
            "to work on the derivation.");
      }
      infos.push_back(parseInfo2_18(el));
    }
  } else if (j.is_object()) {
    for (auto& [path, el] : j.items()) {
      if (el.is_null()) {
        throw std::runtime_error(
            "Invalid path: " + path +
            ". Make sure that it is built, or pass '--derivation' if you want "
            "to work on the derivation.");
      }
      infos.push_back(parseInfo2_19(path, el));
    }
  } else {
    throw std::runtime_error(
        "Unexpected nix path-info output: expected array (nix<=2.18) or "
        "object (nix>=2.19).");
  }

  if (infos.empty())
    throw std::runtime_error("invariant violation: getPathInfo returned []");

  std::vector<StorePath<Unit>> result;
  result.reserve(infos.size());
  for (auto& info : infos) {
    auto name = mkStoreName(nixStore, info.path);
    if (!name)
      throw std::runtime_error("Failed parsing Nix store path: " + info.path);
    StorePath<Unit> sp;
    sp.name = *name;
    sp.size = info.narSize;
    sp.signatures = std::move(info.signatures);
    for (auto& r : info.references) {
      auto rn = mkStoreName(nixStore, r);
      if (!rn)
        throw std::runtime_error("Failed parsing Nix store path: " + r);
      if (*rn != sp.name) sp.refs.push_back(*rn);
    }
    result.push_back(std::move(sp));
  }
  return result;
}

// ---- withStoreEnv ----------------------------------------------------------

void withStoreEnv(const StoreEnvOptions& opts,
                  const std::vector<Installable>& installables,
                  const std::function<void(const StoreEnv<Unit>&)>& cb,
                  Timing* timing, Progress* progress) {
  // The default store directory is fixed by Nix. Avoid starting
  // nix-instantiate for the common case, while retaining the query for a
  // custom store URL.
  if (progress) progress->indeterminate("querying nix");
  NixStore nixStore;
  {
    Timing::Section ts(timing, "  store dir");
    nixStore = opts.storeURL ? getStoreDir(opts.storeURL)
                             : mkNixStore("/nix/store");
  }

  // Store paths do not require flake evaluation. Resolve symlinks locally so
  // the recursive path-info request can also identify the roots. This merges
  // the old roots and closure requests into one Nix invocation.
  std::vector<StoreName> directRoots;
  std::set<StoreName> directRootSet;
  bool directStorePaths = !opts.file && !opts.isDerivation;
  if (directStorePaths) {
    directRoots.reserve(installables.size());
    for (const auto& installable : installables) {
      std::error_code ec;
      auto resolved = fs::canonical(installable.text, ec);
      auto name = ec ? std::optional<StoreName>{}
                     : mkStoreName(nixStore, resolved.string());
      if (!name) {
        directStorePaths = false;
        break;
      }
      if (directRootSet.insert(*name).second)
        directRoots.push_back(std::move(*name));
    }
  }

  // Only installables requiring evaluation need Nix version detection. The
  // old version is still supported for flake/file/derivation invocations.
  NixVersion nixVersion = NixVersion::Newer;
  if (!directStorePaths) {
    Timing::Section ts(timing, "  nix version");
    nixVersion = getNixVersion();
  }

  if (opts.isDerivation && nixVersion < NixVersion::Nix2_4) {
    std::fprintf(stderr,
                 "Warning: --derivation flag is ignored on Nix versions "
                 "older than 2.4.\n");
  }

  PathInfoOptions rootOpts;
  rootOpts.isDerivation = opts.isDerivation;
  rootOpts.isRecursive = false;
  rootOpts.isImpure = opts.isImpure;
  rootOpts.storeURL = opts.storeURL;
  rootOpts.file = opts.file;
  rootOpts.needsExperimentalFeatures = !directStorePaths;
  std::vector<StorePath<Unit>> rootsRaw;
  PathInfoOptions closureOpts = rootOpts;
  closureOpts.isRecursive = true;
  std::vector<Installable> closureInstallables = installables;
  if (!directStorePaths) {
    {
      Timing::Section ts(timing, "  path-info roots");
      if (progress) progress->indeterminate("querying roots");
      rootsRaw = getPathInfo(nixStore, nixVersion, rootOpts, installables);
    }

    if (rootsRaw.empty()) throw std::runtime_error("No matching store paths");

    // Fetch the full closure by re-querying the root store paths. This keeps
    // flake and --file resolution separate from the recursive query.
    closureInstallables.clear();
    for (const auto& r : rootsRaw)
      closureInstallables.push_back({storeNameToPath(r.name)});
    closureOpts.file.reset();
    closureOpts.needsExperimentalFeatures = false;
  }
  std::vector<StorePath<Unit>> closure;
  {
    Timing::Section ts(timing, "  path-info closure");
    if (progress) progress->indeterminate("fetching closure");
    closure =
        getPathInfo(nixStore, nixVersion, closureOpts, closureInstallables);
  }

  if (directStorePaths) {
    rootsRaw.reserve(directRoots.size());
    for (const auto& root : directRoots) {
      auto it = std::find_if(closure.begin(), closure.end(),
                             [&](const auto& path) { return path.name == root; });
      if (it == closure.end())
        throw std::runtime_error("Root not found in recursive path-info: " +
                                 storeNameToPath(root));
      rootsRaw.push_back(*it);
    }
  }

  StoreEnv<Unit> env;
  for (auto& sp : closure) env.paths.emplace(sp.name, std::move(sp));
  for (const auto& r : rootsRaw) env.roots.push_back(r.name);

  cb(env);
}

// ---- dot -------------------------------------------------------------------

std::string storeEnvToDot(const StoreEnv<Unit>& env) {
  std::set<std::pair<std::string, std::string>> all;
  std::unordered_set<const StorePath<Unit>*> seen;
  auto pending = seGetRoots(env);
  while (!pending.empty()) {
    auto* path = pending.back();
    pending.pop_back();
    if (!seen.insert(path).second) continue;
    auto from = storeNameToShortText(path->name);
    for (const auto& ref : path->refs) {
      all.emplace(from, storeNameToShortText(ref));
      pending.push_back(&seLookup(env, ref));
    }
  }

  std::ostringstream os;
  os << "strict digraph {\n";
  for (const auto& [from, to] : all) {
    os << "  \"" << from << "\" -> \"" << to << "\";\n";
  }
  os << "}\n";
  return os.str();
}

}  // namespace nix_tree
