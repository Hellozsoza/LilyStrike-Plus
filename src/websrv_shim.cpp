// ============================================================================
// websrv_shim.cpp - implementation of the WebServer-compatible facade +
//                   in-process virtual dispatcher for BLE Companion App RPC
// ============================================================================
#include "websrv_shim.h"
#include <map>
#include <utility>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// ---- shim plumbing: current request + per-request raw body ----
static SemaphoreHandle_t s_dispatchMtx = nullptr;
static AsyncWebServerRequest* s_cur = nullptr;
static String* s_curBody = nullptr;
static String s_qHeaders;
static std::map<AsyncWebServerRequest*, String> s_bodies;

// ---- virtual request context (used by BLE Companion RPC) ----
static const VirtualRequest* s_virtReq = nullptr;
static VirtualResponse*      s_virtResp = nullptr;
static String                s_virtPath;
static WebRequestMethod      s_virtMethod = HTTP_GET;
static std::vector<std::pair<String, String>> s_virtParams;

static void lockDispatch() {
    if (!s_dispatchMtx) s_dispatchMtx = xSemaphoreCreateRecursiveMutex();
    if (s_dispatchMtx) xSemaphoreTakeRecursive(s_dispatchMtx, portMAX_DELAY);
}
static void unlockDispatch() {
    if (s_dispatchMtx) xSemaphoreGiveRecursive(s_dispatchMtx);
}

static String urlDecode(const String& in) {
    String out;
    out.reserve(in.length());
    for (size_t i = 0; i < in.length(); i++) {
        char c = in[i];
        if (c == '+') {
            out += ' ';
        } else if (c == '%' && i + 2 < in.length()) {
            char hex[3] = { in[i + 1], in[i + 2], 0 };
            out += (char)strtol(hex, nullptr, 16);
            i += 2;
        } else {
            out += c;
        }
    }
    return out;
}

static void parseQueryString(const String& qs, std::vector<std::pair<String, String>>& out) {
    int start = 0;
    int len = qs.length();
    while (start < len) {
        int amp = qs.indexOf('&', start);
        if (amp < 0) amp = len;
        String pair = qs.substring(start, amp);
        if (pair.length()) {
            int eq = pair.indexOf('=');
            if (eq >= 0) {
                out.emplace_back(urlDecode(pair.substring(0, eq)), urlDecode(pair.substring(eq + 1)));
            } else {
                out.emplace_back(urlDecode(pair), "");
            }
        }
        start = amp + 1;
    }
}

static WebRequestMethod parseMethod(const String& m) {
    if (m.equalsIgnoreCase("POST"))   return HTTP_POST;
    if (m.equalsIgnoreCase("DELETE")) return HTTP_DELETE;
    if (m.equalsIgnoreCase("PUT"))    return HTTP_PUT;
    if (m.equalsIgnoreCase("PATCH"))  return HTTP_PATCH;
    if (m.equalsIgnoreCase("HEAD"))   return HTTP_HEAD;
    return HTTP_GET;
}

WebSrvShim::WebSrvShim(uint16_t port) : _srv(port) {
    if (!s_dispatchMtx) s_dispatchMtx = xSemaphoreCreateRecursiveMutex();
}

void WebSrvShim::on(const char* path, WebRequestMethodComposite method, THandlerFunction fn) {
    _routes.push_back({ String(path), method, fn });

    auto* h = new AsyncCallbackWebHandler();
    h->setUri(AsyncURIMatcher::exact(path)); h->setMethod(method);
    h->onBody([](AsyncWebServerRequest* r, uint8_t* d, size_t len, size_t index, size_t total) {
        s_bodies[r] += String((const char*)d, len);
        if (s_bodies[r].length() > 65536) s_bodies[r] = s_bodies[r].substring(0, 65536);
    });
    h->onRequest([fn](AsyncWebServerRequest* r) {
        lockDispatch();
        s_cur = r;
        s_curBody = &s_bodies[r];
        s_qHeaders = "";
        fn();
        s_bodies.erase(r);
        s_cur = nullptr; s_curBody = nullptr;
        unlockDispatch();
    });
    _srv.addHandler(h);
}

bool WebSrvShim::dispatchVirtual(const VirtualRequest& req, VirtualResponse& resp) {
    String cleanPath = req.path;
    String combinedQuery = req.query;
    int qpos = cleanPath.indexOf('?');
    if (qpos >= 0) {
        String inlineQ = cleanPath.substring(qpos + 1);
        cleanPath = cleanPath.substring(0, qpos);
        if (combinedQuery.length()) combinedQuery = inlineQ + "&" + combinedQuery;
        else                        combinedQuery = inlineQ;
    }
    if (!cleanPath.startsWith("/")) cleanPath = "/" + cleanPath;

    WebRequestMethod m = parseMethod(req.method);
    THandlerFunction fn = nullptr;
    for (const auto& r : _routes) {
        if (r.path == cleanPath && (r.method & m)) {
            fn = r.fn;
            break;
        }
    }
    if (!fn) {
        resp.code = 404;
        resp.contentType = "application/json";
        resp.body = "{\"ok\":false,\"error\":\"route not found\"}";
        return false;
    }

    lockDispatch();
    s_cur = nullptr;
    s_curBody = nullptr;
    s_virtReq = &req;
    s_virtResp = &resp;
    s_virtPath = cleanPath;
    s_virtMethod = m;
    s_virtParams.clear();
    if (combinedQuery.length()) parseQueryString(combinedQuery, s_virtParams);
    s_qHeaders = "";

    resp.code = 200;
    resp.contentType = "application/json";
    resp.body = "";
    resp.headers = "";

    fn();

    s_virtReq = nullptr;
    s_virtResp = nullptr;
    s_virtParams.clear();
    unlockDispatch();
    return true;
}

void WebSrvShim::adoptRequest(AsyncWebServerRequest* r, const String& body) {
    lockDispatch();
    s_cur = r;
    s_bodies[r] = body;
    s_curBody = &s_bodies[r];
    s_qHeaders = "";
}

void WebSrvShim::releaseRequest() {
    if (s_cur) { s_bodies.erase(s_cur); }
    s_cur = nullptr; s_curBody = nullptr;
    unlockDispatch();
}

void WebSrvShim::onNotFound(THandlerFunction fn) {
    auto* h = new AsyncCallbackWebHandler();
    h->setUri("/*");
    h->setMethod((WebRequestMethodComposite)(HTTP_GET | HTTP_POST));
    h->onRequest([fn](AsyncWebServerRequest* r) {
        lockDispatch();
        s_cur = r; s_curBody = &s_bodies[r]; s_qHeaders = "";
        fn();
        s_bodies.erase(r);
        s_cur = nullptr; s_curBody = nullptr;
        unlockDispatch();
    });
    _srv.addHandler(h);
}

String WebSrvShim::arg(const char* key) {
    if (s_virtReq) {
        if (strcmp(key, "plain") == 0) return s_virtReq->body;
        for (const auto& kv : s_virtParams) {
            if (kv.first == key) return kv.second;
        }
        return "";
    }
    if (!s_cur) return "";
    if (strcmp(key, "plain") == 0) return s_curBody ? *s_curBody : String();
    if (s_cur->method() == HTTP_GET) {
        for (int i = 0; i < s_cur->params(); i++)
            if (s_cur->getParam(i)->name() == key) return s_cur->getParam(i)->value();
    } else {
        if (auto* p = s_cur->getParam(key)) return p->value();
    }
    return "";
}

bool WebSrvShim::hasArg(const char* key) { return arg(key).length() > 0; }

int WebSrvShim::args() {
    if (s_virtReq) return (int)s_virtParams.size();
    return s_cur ? s_cur->params() : 0;
}

String WebSrvShim::argName(int i) {
    if (s_virtReq) {
        return (i >= 0 && i < (int)s_virtParams.size()) ? s_virtParams[i].first : String();
    }
    return (s_cur && i < s_cur->params()) ? s_cur->getParam(i)->name() : String();
}

String WebSrvShim::uri() {
    if (s_virtReq) return s_virtPath;
    return s_cur ? s_cur->url() : String("/");
}

WebRequestMethod WebSrvShim::method() {
    if (s_virtReq) return s_virtMethod;
    return s_cur ? (WebRequestMethod)s_cur->method() : HTTP_GET;
}

bool WebSrvShim::hasHeader(const char* name) {
    if (s_virtReq) {
        if (strcasecmp(name, "Cookie") == 0)        return s_virtReq->cookie.length() > 0;
        if (strcasecmp(name, "Authorization") == 0) return s_virtReq->auth.length() > 0;
        if (strcasecmp(name, "Content-Type") == 0)  return s_virtReq->contentType.length() > 0;
        return false;
    }
    return s_cur && s_cur->hasHeader(name);
}

String WebSrvShim::header(const char* name) {
    if (s_virtReq) {
        if (strcasecmp(name, "Cookie") == 0)        return s_virtReq->cookie;
        if (strcasecmp(name, "Authorization") == 0) return s_virtReq->auth;
        if (strcasecmp(name, "Content-Type") == 0)  return s_virtReq->contentType;
        return "";
    }
    if (!s_cur) return "";
    const AsyncWebHeader* h = s_cur->getHeader(name);
    return h ? h->value() : String();
}

void WebSrvShim::sendHeader(const String& name, const String& value, bool) {
    s_qHeaders += name + ":" + value + "\n";
}

void WebSrvShim::send(int code, const char* ctype, const String& content) {
    if (s_virtResp) {
        s_virtResp->code = code;
        s_virtResp->contentType = ctype ? ctype : "text/plain";
        s_virtResp->body = content;
        s_virtResp->headers = s_qHeaders;
        return;
    }
    if (!s_cur) return;
    AsyncWebServerResponse* res = s_cur->beginResponse(code, ctype, content);
    res->addHeader("Cache-Control", "no-store");
    int start = 0;
    while (start < (int)s_qHeaders.length()) {
        int nl = s_qHeaders.indexOf('\n', start);
        if (nl < 0) break;
        int colon = s_qHeaders.indexOf(':', start);
        if (colon > start) res->addHeader(s_qHeaders.substring(start, colon),
                                         s_qHeaders.substring(colon + 1, nl));
        start = nl + 1;
    }
    s_cur->send(res);
}

void WebSrvShim::streamFile(File& f, const char* type) {
    if (!s_cur && !s_virtResp) return;
    String out; out.reserve(f.size() + 1);
    size_t maxCap = s_virtResp ? (64 * 1024) : (512 * 1024);
    while (f.available()) {
        char buf[1024];
        int n = f.read((uint8_t*)buf, sizeof(buf));
        if (n <= 0) break;
        out.concat(buf, n);
        if (out.length() > maxCap) break;
    }
    send(200, type, out);
}

void WebSrvShim::sendFSFile(fs::FS& fs, const String& path, const char* type) {
    if (s_virtResp) {
        File f = fs.open(path, "r");
        if (!f) { send(404, "text/plain", "file not found"); return; }
        streamFile(f, type);
        f.close();
        return;
    }
    if (!s_cur) return;
    AsyncWebServerResponse* res = s_cur->beginResponse(fs, path, type);
    if (!res) { send(500, (const char*)"text/plain", "file open failed"); return; }
    int start = 0;
    while (start < (int)s_qHeaders.length()) {
        int nl = s_qHeaders.indexOf('\n', start);
        if (nl < 0) break;
        int colon = s_qHeaders.indexOf(':', start);
        if (colon > start) res->addHeader(s_qHeaders.substring(start, colon),
                                         s_qHeaders.substring(colon + 1, nl));
        start = nl + 1;
    }
    s_cur->send(res);
}
