#include <microhttpd.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>

#include <cstdio>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <system_error>

#include "WebAssets.h"
#include "nix-tree/Web.h"

namespace nix_tree {
namespace {

// These buffers live at least as long as the daemon. No requests touch
// the filesystem, invoke Nix, or mutate the snapshot.
MHD_Result respond(MHD_Connection* connection, unsigned status,
                   const char* mime, std::string_view body) {
  auto* response = MHD_create_response_from_buffer(
      body.size(), const_cast<char*>(body.data()), MHD_RESPMEM_PERSISTENT);
  if (!response) return MHD_NO;
  MHD_add_response_header(response, "Content-Type", mime);
  MHD_add_response_header(response, "Cache-Control", "no-store");
  MHD_add_response_header(response, "X-Content-Type-Options", "nosniff");
  MHD_add_response_header(response, "Referrer-Policy", "no-referrer");
  MHD_add_response_header(response, "Cross-Origin-Resource-Policy",
                          "same-origin");
  MHD_add_response_header(
      response, "Content-Security-Policy",
      "default-src 'none'; script-src 'self'; style-src 'self'; "
      "img-src data:; frame-ancestors 'none'; base-uri 'none'; "
      "form-action 'none'");
  if (status == 405) MHD_add_response_header(response, "Allow", "GET, HEAD");
  auto result = MHD_queue_response(connection, status, response);
  MHD_destroy_response(response);
  return result;
}

bool localHost(MHD_Connection* connection) {
  const char* host =
      MHD_lookup_connection_value(connection, MHD_HEADER_KIND, "Host");
  auto* info = MHD_get_connection_info(connection, MHD_CONNECTION_INFO_DAEMON);
  if (!info || !host) return false;
  auto* bound = MHD_get_daemon_info(info->daemon, MHD_DAEMON_INFO_BIND_PORT);
  if (!bound) return false;
  std::string_view value(host);
  auto colon = value.find(':');
  auto name = value.substr(0, colon);
  if (name != "127.0.0.1" && name != "localhost") return false;
  if (colon == std::string_view::npos) return bound->port == 80;
  char port[6];
  std::snprintf(port, sizeof(port), "%u", static_cast<unsigned>(bound->port));
  return value.substr(colon + 1) == port;
}

MHD_Result request(void* context, MHD_Connection* connection, const char* url,
                   const char* method, const char*, const char*, size_t*,
                   void**) {
  if (!localHost(connection))
    return respond(connection, 403, "text/plain", "Invalid host");
  std::string_view verb(method);
  if (verb != "GET" && verb != "HEAD")
    return respond(connection, 405, "text/plain",
                   "Only GET and HEAD are supported");
  std::string_view path(url);
  if (path == "/")
    return respond(connection, 200, "text/html; charset=utf-8",
                   *static_cast<const std::string_view*>(context));
  if (path == "/app.js")
    return respond(connection, 200, "text/javascript; charset=utf-8",
                   assets::js);
  if (path == "/style.css")
    return respond(connection, 200, "text/css; charset=utf-8", assets::css);
  return respond(connection, 404, "text/plain", "Not found");
}

struct StopSignals {
  sigset_t mask, previous;
  StopSignals() {
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    if (int rc = pthread_sigmask(SIG_BLOCK, &mask, &previous))
      throw std::system_error(rc, std::generic_category(),
                              "Blocking stop signals");
  }
  ~StopSignals() { pthread_sigmask(SIG_SETMASK, &previous, nullptr); }
};

}  // namespace

void serveWeb(const std::string& page, uint16_t port) {
  StopSignals signals;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = htons(port);
  std::string_view content(page);
  std::unique_ptr<MHD_Daemon, decltype(&MHD_stop_daemon)> server(
      MHD_start_daemon(MHD_USE_AUTO_INTERNAL_THREAD, port, nullptr, nullptr,
                       request, &content, MHD_OPTION_SOCK_ADDR,
                       reinterpret_cast<const sockaddr*>(&address),
                       MHD_OPTION_CONNECTION_LIMIT, 32u,
                       MHD_OPTION_CONNECTION_TIMEOUT, 10u, MHD_OPTION_END),
      MHD_stop_daemon);
  if (!server)
    throw std::runtime_error(
        "Cannot listen on 127.0.0.1" +
        (port ? ":" + std::to_string(port) + ". Try --port 0." : "."));
  const auto* bound =
      MHD_get_daemon_info(server.get(), MHD_DAEMON_INFO_BIND_PORT);
  if (!bound || !bound->port)
    throw std::runtime_error("Cannot determine local web port");
  std::cout << "http://127.0.0.1:" << bound->port << "/\n" << std::flush;
  std::cerr << "Open this URL in a browser. Press Ctrl+C to stop.\n";
  int signal;
  if (int rc = sigwait(&signals.mask, &signal))
    throw std::system_error(rc, std::generic_category(),
                            "Waiting for stop signal");
}

}  // namespace nix_tree
