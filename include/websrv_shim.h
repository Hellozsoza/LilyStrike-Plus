// ============================================================================
// websrv_shim.h - WebServer-compatible facade over ESPAsyncWebServer
// ----------------------------------------------------------------------------
// WHY: ~110 route handlers in webserver.cpp + mcp.cpp were written against the
// synchronous ESP32 WebServer API (server.arg("plain"), server.send(...),
// server.sendHeader(...), server.header("Cookie"), ...). This shim keeps the
// original handler code untouched and also provides an in-process virtual
// request dispatcher (dispatchVirtual) so the BLE Companion GATT Server can
// invoke EVERY WebUI /api/* endpoint directly with zero code duplication, even
// when WiFi is off.
// ============================================================================
#pragma once
#include <Arduino.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <FS.h>
#include <vector>

struct VirtualRequest {
    String method = "GET";   // "GET", "POST", "DELETE", "PUT"
    String path   = "/";     // "/api/status" (may include ?query)
    String query;            // optional extra query string "a=1&b=2"
    String body;             // raw request body (JSON / text)
    String cookie;           // optional Cookie header (e.g. "sid=...")
    String auth;             // optional Authorization header
    String contentType = "application/json";
};

struct VirtualResponse {
    int    code = 404;
    String contentType = "application/json";
    String body;
    String headers;          // newline-delimited "Name:Value\n"
};

class WebSrvShim {
public:
    typedef void (*THandlerFunction)();
    explicit WebSrvShim(uint16_t port);

    // ---- registration (routed through the async server + virtual table) ----
    void on(const char* path, WebRequestMethodComposite method, THandlerFunction fn);
    void onNotFound(THandlerFunction fn);

    // ---- in-process virtual dispatch (used by BLE Companion App server) ----
    bool dispatchVirtual(const VirtualRequest& req, VirtualResponse& resp);

    // ---- request surface used by handlers ----
    String arg(const char* key);            // "plain" = raw body; else query param
    String arg(const String& key) { return arg(key.c_str()); }
    bool hasArg(const char* key);
    int args();                             // count of query params
    String argName(int i);
    String uri();
    WebRequestMethod method();

    bool hasHeader(const char* name);
    String header(const char* name);

    void sendHeader(const String& name, const String& value, bool first = false);
    void send(int code, const char* content_type = "text/plain", const String& content = String(""));
    void streamFile(File& f, const char* type);
    void sendFSFile(fs::FS& fs, const String& path, const char* type);

    // ---- lifecycle ----
    void begin() { _srv.begin(); }
    void stop()  { _srv.end();  }
    void handleClient() {}
    AsyncWebServer& raw() { return _srv; }
    void adoptRequest(AsyncWebServerRequest* r, const String& body);
    void releaseRequest();

private:
    struct RouteEntry {
        String path;
        WebRequestMethodComposite method;
        THandlerFunction fn;
    };
    AsyncWebServer _srv;
    std::vector<RouteEntry> _routes;
};
