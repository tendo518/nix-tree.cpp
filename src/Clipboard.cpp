#include "nix-tree/Clipboard.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace nix_tree {

namespace {

struct Cmd {
  const char* prog;
  std::vector<std::string> args;
};

// Run `cmd args` with `txt` on stdin, returning true on success. Times out
// after 1s (matches the Haskell implementation).
bool runCmd(const std::string& txt, const Cmd& cmd, std::string& err) {
  int in[2];
  if (pipe(in) != 0) {
    err = "pipe failed";
    return false;
  }

  pid_t pid = fork();
  if (pid < 0) {
    err = "fork failed";
    return false;
  }

  if (pid == 0) {
    // child
    close(in[1]);
    dup2(in[0], STDIN_FILENO);
    close(in[0]);
    // Build argv.
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(cmd.prog));
    for (const auto& a : cmd.args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    execvp(cmd.prog, argv.data());
    _exit(127);
  }

  // parent
  close(in[0]);
  ssize_t off = 0;
  while (off < (ssize_t)txt.size()) {
    ssize_t n = write(in[1], txt.data() + off, txt.size() - off);
    if (n <= 0) break;
    off += n;
  }
  close(in[1]);

  auto fut = std::async(std::launch::async, [pid] {
    int status = 0;
    waitpid(pid, &status, 0);
    return status;
  });
  if (fut.wait_for(std::chrono::seconds(1)) == std::future_status::timeout) {
    kill(pid, SIGTERM);
    int status = 0;
    waitpid(pid, &status, 0);
    err = "timed out";
    return false;
  }
  int status = fut.get();
  if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return true;
  err = "failed with exit code " + std::to_string(WEXITSTATUS(status));
  return false;
}

}  // namespace

std::vector<std::string> copy(const std::string& txt) {
  static const Cmd cmds[] = {
      {"xsel", {"-i", "-b"}},
      {"xclip", {"-selection", "clipboard"}},
      {"wl-copy", {}},
      {"pbcopy", {}},
  };
  std::vector<std::string> errs;
  for (const auto& cmd : cmds) {
    std::string err;
    if (runCmd(txt, cmd, err)) return {};
    std::string prog = cmd.prog;
    std::string args = prog;
    for (const auto& a : cmd.args) {
      args += " ";
      args += a;
    }
    errs.push_back("Running " + args + " " + err + ".");
  }
  return errs;
}

}  // namespace nix_tree
