#include "chartfox.h"

#include <cmath>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>

#include "json_mini.h"

namespace xpt {
namespace chartfox {

const char* const kClientId = "01a28121-1532-792f-b78a-2f1f83f875d7";

std::string apiBase() { return "https://api.chartfox.org"; }
std::string redirectUri() { return "http://127.0.0.1:" + std::to_string(kRedirectPort) + "/chartfox"; }
std::string baseScopes() {
    return "airports:view charts:index charts:view charts:files charts:geos oauth:user:name";
}
// Error reports: ChartFox has not allowed them to XPTablet's client yet (2026-12-16: its sign-in page refuses the scope with a 403 of
// its own, never coming back to the tablet), so they are neither asked for nor offered until it does: then set this true.
static bool g_reportsAllowed = false;
bool reportsAllowed() { return g_reportsAllowed; }
void setReportsAllowed(bool on) { g_reportsAllowed = on; }
std::string scopes() { return g_reportsAllowed ? baseScopes() + " oauth:user:errorreports:create" : baseScopes(); }

// ---- SHA-256 (FIPS 180-4), for the PKCE challenge ----------------------------------------------------------------------------------
std::string sha256(const std::string& data) {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::string m = data;
    const uint64_t bits = (uint64_t)data.size() * 8;
    m += (char)0x80;
    while (m.size() % 64 != 56) m += (char)0;
    for (int i = 7; i >= 0; --i) m += (char)((bits >> (i * 8)) & 0xff);
    auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    for (size_t off = 0; off < m.size(); off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t)(unsigned char)m[off + i * 4] << 24 | (uint32_t)(unsigned char)m[off + i * 4 + 1] << 16 |
                   (uint32_t)(unsigned char)m[off + i * 4 + 2] << 8 | (uint32_t)(unsigned char)m[off + i * 4 + 3];
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25), ch = (e & f) ^ (~e & g);
            const uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22), mj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + mj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    std::string out;
    for (uint32_t v : h) for (int i = 3; i >= 0; --i) out += (char)((v >> (i * 8)) & 0xff);
    return out;
}

std::string base64url(const std::string& raw) {
    static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    size_t i = 0;
    for (; i + 2 < raw.size(); i += 3) {
        const uint32_t v = (uint32_t)(unsigned char)raw[i] << 16 | (uint32_t)(unsigned char)raw[i + 1] << 8 | (unsigned char)raw[i + 2];
        out += A[v >> 18]; out += A[(v >> 12) & 63]; out += A[(v >> 6) & 63]; out += A[v & 63];
    }
    if (raw.size() - i == 1) { const uint32_t v = (uint32_t)(unsigned char)raw[i] << 16; out += A[v >> 18]; out += A[(v >> 12) & 63]; }
    else if (raw.size() - i == 2) {
        const uint32_t v = (uint32_t)(unsigned char)raw[i] << 16 | (uint32_t)(unsigned char)raw[i + 1] << 8;
        out += A[v >> 18]; out += A[(v >> 12) & 63]; out += A[(v >> 6) & 63];
    }
    return out;
}

std::string randomUrlToken(size_t bytes) {
    std::random_device rd;   // (the system's own random source: /dev/urandom, Windows' RtlGenRandom, macOS' arc4random)
    std::string raw;
    while (raw.size() < bytes) { const unsigned v = rd(); for (int k = 0; k < 4 && raw.size() < bytes; ++k) raw += (char)((v >> (k * 8)) & 0xff); }
    return base64url(raw);
}

std::string pkceChallenge(const std::string& verifier) { return base64url(sha256(verifier)); }

std::string urlEncode(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
        else { char b[4]; std::snprintf(b, sizeof b, "%%%02X", c); out += b; }
    }
    return out;
}

std::string authorizeUrl(const std::string& state, const std::string& challenge, const std::string& scope) {
    return apiBase() + "/oauth/authorize?response_type=code&client_id=" + urlEncode(kClientId) + "&redirect_uri=" + urlEncode(redirectUri()) +
           "&scope=" + urlEncode(scope.empty() ? scopes() : scope) + "&state=" + urlEncode(state) + "&code_challenge=" + urlEncode(challenge) + "&code_challenge_method=S256";
}
std::string tokenUrl() { return apiBase() + "/oauth/token"; }
std::string codeForm(const std::string& code, const std::string& verifier, bool withRedirect) {
    return "grant_type=authorization_code&client_id=" + urlEncode(kClientId) + (withRedirect ? "&redirect_uri=" + urlEncode(redirectUri()) : std::string()) +
           "&code=" + urlEncode(code) + (verifier.empty() ? std::string() : "&code_verifier=" + urlEncode(verifier));
}
std::string refreshForm(const std::string& refreshToken) {
    return "grant_type=refresh_token&client_id=" + urlEncode(kClientId) + "&refresh_token=" + urlEncode(refreshToken);   // (no scope: the same as signed in with)
}

Token readToken(const std::string& body, long long now) {
    Token t;
    wx::Json j;
    if (!wx::parseJson(body, j) || j.type != wx::Json::Obj) { t.error = "ChartFox's answer could not be read"; return t; }
    if (const wx::Json* e = j.get("error")) {   // (OAuth's own: invalid_grant, invalid_client...)
        const wx::Json* d = j.get("error_description");
        t.code = e->asString();
        if (const wx::Json* h = j.get("hint")) t.hint = h->asString();
        t.error = d ? d->asString() : e->asString();
        if (t.error.empty()) t.error = "ChartFox refused the sign-in";
        return t;
    }
    if (const wx::Json* a = j.get("access_token")) t.access = a->asString();
    if (const wx::Json* r = j.get("refresh_token")) t.refresh = r->asString();
    if (const wx::Json* x = j.get("expires_in")) t.expiresAt = now + (long long)x->asNum(3600);
    else t.expiresAt = now + 3600;
    t.ok = !t.access.empty();
    if (!t.ok) t.error = "ChartFox sent no token";
    return t;
}

std::string readUserName(const std::string& body) {
    wx::Json root;
    if (!wx::parseJson(body, root) || root.type != wx::Json::Obj) return "";
    const wx::Json* d = root.get("data");
    const wx::Json& j = d && d->type == wx::Json::Obj ? *d : root;
    if (const wx::Json* n = j.get("full_name")) if (!n->asString().empty()) return n->asString();
    std::string a, b;
    if (const wx::Json* n = j.get("first_name")) a = n->asString();
    if (const wx::Json* n = j.get("last_name")) b = n->asString();
    return a + (a.empty() || b.empty() ? "" : " ") + b;
}

std::string runwayKey(const std::string& rwy) {
    std::string r;
    for (char c : rwy) if (!std::isspace((unsigned char)c)) r += (char)std::toupper((unsigned char)c);
    if (r.compare(0, 2, "RW") == 0) r = r.substr(r.size() > 3 && r[2] == 'Y' ? 3 : 2);
    if (!r.empty() && std::isdigit((unsigned char)r[0]) && (r.size() == 1 || !std::isdigit((unsigned char)r[1]))) r = "0" + r;
    return r;
}

static void readMeta(const wx::Json* meta, Chart& c) {
    if (!meta || meta->type != wx::Json::Arr) return;
    for (const wx::Json& m : meta->arr) {
        const wx::Json* t = m.get("type");
        const wx::Json* v = m.get("value");
        if (!t || !v || v->type != wx::Json::Arr) continue;
        const int ty = (int)t->asNum(-1);
        for (const wx::Json& x : v->arr) {
            const std::string s = x.asString();
            if (s.empty()) continue;
            if (ty == 0) c.runways.push_back(runwayKey(s));
            else if (ty == 1) c.procs.push_back(s);
        }
    }
}
static Chart readOverview(const wx::Json& o) {
    Chart c;
    if (const wx::Json* v = o.get("id")) c.id = v->asString();
    if (const wx::Json* v = o.get("parent_id")) c.parentId = v->asString();
    if (const wx::Json* v = o.get("name")) c.name = v->asString();
    if (const wx::Json* v = o.get("code")) c.code = v->asString();
    if (const wx::Json* v = o.get("type")) c.type = (int)v->asNum(0);
    if (const wx::Json* v = o.get("has_georeferences")) c.geo = v->type == wx::Json::Bool && v->b;
    readMeta(o.get("meta"), c);
    return c;
}

std::string airportChartsUrl(const std::string& icao) { return apiBase() + "/v2/airports/" + urlEncode(icao) + "/charts/grouped"; }
AirportCharts readGroupedCharts(const std::string& icao, const std::string& body) {
    AirportCharts a;
    a.icao = icao;
    wx::Json j;
    if (!wx::parseJson(body, j) || j.type != wx::Json::Obj) { a.error = "ChartFox's answer could not be read"; return a; }
    const wx::Json* d = j.get("data");
    if (!d) { a.error = "ChartFox has no charts for " + icao; return a; }
    auto add = [&](const wx::Json& list) { if (list.type == wx::Json::Arr) for (const wx::Json& o : list.arr) { Chart c = readOverview(o); if (!c.id.empty()) a.charts.push_back(c); } };
    if (d->type == wx::Json::Obj) for (const wx::Json& list : d->arr) add(list);   // (keyed by type)
    else if (d->type == wx::Json::Arr) add(*d);                                     // (an empty group comes as [])
    a.ok = true;
    return a;
}

std::string chartUrl(const std::string& id) { return apiBase() + "/v2/charts/" + urlEncode(id); }
ChartFile readChart(const std::string& body) {
    ChartFile c;
    wx::Json root;
    if (!wx::parseJson(body, root) || root.type != wx::Json::Obj) { c.error = "ChartFox's answer could not be read"; return c; }
    const wx::Json* d = root.get("data");   // (as the airport's list comes: in "data"; the documentation's example without)
    const wx::Json& j = d && d->type == wx::Json::Obj ? *d : root;
    if (!j.get("id")) { c.error = "ChartFox's answer could not be read"; return c; }
    auto str = [&](const char* k) { const wx::Json* v = j.get(k); return v ? v->asString() : std::string(); };
    c.id = str("id"); c.name = str("name"); c.code = str("code"); c.url = str("url"); c.viewUrl = str("view_url"); c.airport = str("airport_icao");
    if (const wx::Json* ty = j.get("type")) c.type = (int)ty->asNum(0);
    if (const wx::Json* v = j.get("requires_preauth")) c.preauth = v->type == wx::Json::Bool && v->b;
    if (const wx::Json* files = j.get("files")) if (files->type == wx::Json::Arr)
        for (const wx::Json& fl : files->arr) {
            const wx::Json* t = fl.get("type"); const wx::Json* u = fl.get("url");
            if (!t || !u) continue;
            if ((int)t->asNum(-1) == 0 && c.pdf.empty()) c.pdf = u->asString();
            if ((int)t->asNum(-1) == 1 && c.img.empty()) c.img = u->asString();
        }
    if (const wx::Json* src = j.get("source")) if (src->type == wx::Json::Obj) {
        if (const wx::Json* v = src->get("display_name")) c.source = v->asString();
        if (const wx::Json* v = src->get("copyright_statement_short")) c.copyright = v->asString();
    }
    if (const wx::Json* g = j.get("georefs")) if (g->type == wx::Json::Arr)
        for (const wx::Json& r : g->arr) {
            GeoRef x;
            if (const wx::Json* v = r.get("tx")) x.tx = v->asNum();
            if (const wx::Json* v = r.get("ty")) x.ty = v->asNum();
            if (const wx::Json* v = r.get("k")) x.k = v->asNum();
            if (const wx::Json* v = r.get("transform_angle")) x.angle = v->asNum();
            if (const wx::Json* v = r.get("pdf_page_rotation")) x.pdfRotation = (int)v->asNum();
            else if (const wx::Json* v2 = r.get("pdf_rotation_angle")) x.pdfRotation = (int)v2->asNum();   // (the name in ChartFox's guide)
            if (const wx::Json* v = r.get("page")) x.page = (int)v->asNum(1);
            c.geo.push_back(x);
        }
    c.ok = true;
    return c;
}
std::string bestFile(const ChartFile& c) {
    if (c.preauth) return c.viewUrl;   // (its disclaimer is chartfox.org's to show)
    if (!c.pdf.empty()) return c.pdf;
    if (!c.img.empty()) return c.img;
    if (!c.url.empty()) return c.url;
    return c.viewUrl;
}

int tabOf(int type) {
    switch (type) {
    case T_GROUND: return 0;
    case T_SID: return 1;
    case T_STAR: return 2;
    case T_APPROACH: case T_TRANSITION: return 3;
    default: return 4;
    }
}

bool forFlight(const Chart& c, const std::string& runway, const std::string& procedure) {
    auto up = [](std::string s) { for (char& ch : s) ch = (char)std::toupper((unsigned char)ch); return s; };
    if (!procedure.empty()) for (const std::string& p : c.procs) if (up(p) == up(procedure)) return true;
    if (!runway.empty()) {
        const std::string k = runwayKey(runway);
        for (const std::string& r : c.runways) if (r == k) return true;
    }
    return false;
}

// ---- Error reports (/v2/user/error-reports): a problem with a chart, sent to ChartFox's team -------------------------------------
std::string errorReportsUrl() { return apiBase() + "/v2/user/error-reports"; }
const char* issueName(int issue) {
    switch (issue) {
    case I_NOT_LOADING: return "Not Loading";
    case I_OUTDATED: return "Outdated";
    case I_MALFORMED: return "Malformed";
    case I_WRONG_METADATA: return "Wrong Details";
    case I_BAD_GEOREF: return "Wrong Position";
    default: return "Other";
    }
}
static std::string jsonStr(const std::string& v) {
    std::string o = "\"";
    for (unsigned char c : v) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c == '\n') o += "\\n";
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}
std::string errorReportBody(const std::string& chartId, int issue, const std::string& message, const std::string& version) {
    if (issue < I_OTHER || issue > I_BAD_GEOREF) issue = I_OTHER;
    return "{\"issue\":" + std::to_string(issue) + ",\"message\":" + jsonStr(message) + ",\"chart_id\":" + jsonStr(chartId) +
           ",\"debug_info\":{\"client\":\"XPTablet\",\"version\":" + jsonStr(version) + "}}";
}
std::string readApiError(const std::string& body) {
    wx::Json j;
    if (!wx::parseJson(body, j) || j.type != wx::Json::Obj) return "";
    if (const wx::Json* m = j.get("message")) if (!m->asString().empty()) return m->asString();
    return "";
}
// ---- Geo-references: a point on the chart (u across, v down: fractions of its width and height, from its top left, turned as
// the geo-reference was made) to EPSG:3857 (Web Mercator metres), and back. ChartFox's transform, world to chart, for a render
// H high: x = (H / k) (cos a (X - tx) + sin a (Y - ty)), y = (H / k) (sin a (X - tx) - cos a (Y - ty)). Its matrix is its own
// inverse, so chart to world is X = tx + (k / H) (cos a x + sin a y), Y = ty + (k / H) (sin a x - cos a y); with x = u W, y = v H:
// X = tx + k (cos a u A + sin a v), Y = ty + k (sin a u A - cos a v), A = W / H (the chart's aspect as turned).
static constexpr double kEarthR = 6378137.0, kPiD = 3.14159265358979323846;
double mercX(double lon) { return kEarthR * lon * kPiD / 180.0; }
double mercY(double lat) { lat = std::max(-85.05112878, std::min(85.05112878, lat)); return kEarthR * std::log(std::tan(kPiD / 4 + lat * kPiD / 360.0)); }
double lonOfX(double x) { return x / kEarthR * 180.0 / kPiD; }
double latOfY(double y) { return (2.0 * std::atan(std::exp(y / kEarthR)) - kPiD / 2) * 180.0 / kPiD; }
void chartToWorld(const GeoRef& g, double aspect, double u, double v, double& X, double& Y) {
    const double a = g.angle * kPiD / 180.0, c = std::cos(a), sn = std::sin(a);
    X = g.tx + g.k * (c * u * aspect + sn * v);
    Y = g.ty + g.k * (sn * u * aspect - c * v);
}
bool worldToChart(const GeoRef& g, double aspect, double X, double Y, double& u, double& v) {
    if (g.k == 0 || aspect <= 0) return false;
    const double a = g.angle * kPiD / 180.0, c = std::cos(a), sn = std::sin(a), dx = X - g.tx, dy = Y - g.ty;
    u = (c * dx + sn * dy) / g.k / aspect;
    v = (sn * dx - c * dy) / g.k;
    return true;
}
void chartToLatLon(const GeoRef& g, double aspect, double u, double v, double& lat, double& lon) {
    double X, Y; chartToWorld(g, aspect, u, v, X, Y); lat = latOfY(Y); lon = lonOfX(X);
}
bool latLonToChart(const GeoRef& g, double aspect, double lat, double lon, double& u, double& v) { return worldToChart(g, aspect, mercX(lon), mercY(lat), u, v); }
int pickGeoRef(const std::vector<GeoRef>& geo, int page, double aspect, double lat, double lon) {
    int best = -1; double bestK = 0;
    for (size_t i = 0; i < geo.size(); ++i) {
        if (geo[i].page != page || geo[i].k <= 0) continue;
        double u, v;
        if (!latLonToChart(geo[i], aspect, lat, lon, u, v) || u < 0 || u > 1 || v < 0 || v > 1) continue;
        if (best < 0 || geo[i].k < bestK) { best = (int)i; bestK = geo[i].k; }   // (an inset: the closer-up one)
    }
    return best;
}
int mainGeoRef(const std::vector<GeoRef>& geo, int page) {
    int best = -1; double bestK = 0;
    for (size_t i = 0; i < geo.size(); ++i)
        if (geo[i].page == page && geo[i].k > 0 && (best < 0 || geo[i].k > bestK)) { best = (int)i; bestK = geo[i].k; }   // (the whole sheet: the widest)
    return best;
}
bool geoPlausible(const GeoRef& g, double aspect, double lat, double lon) {
    double u, v;
    if (g.k <= 0 || !std::isfinite(g.k) || !latLonToChart(g, aspect, lat, lon, u, v)) return false;
    const double sheetM = g.k / std::cos(lat * kPiD / 180.0);   // (the sheet's height in metres on the ground: mercator's scale)
    return u > -1.5 && u < 2.5 && v > -1.5 && v < 2.5 && sheetM > 200 && sheetM < 2.0e6;
}
// How well a geo-reference puts its chart's airport on the chart: 0 on it, more the farther off it (in sheets), and a little for being
// off its middle. A chart's airport is on it: its diagram, its approaches' plan view. Huge: no sane fit (its scale, a bad number)
double airportScore(const GeoRef& g, double aspect, double lat, double lon) {
    double u, v;
    if (!(g.k > 0) || !std::isfinite(g.k) || !std::isfinite(g.angle) || !latLonToChart(g, aspect, lat, lon, u, v) || !std::isfinite(u) || !std::isfinite(v)) return 1e9;
    const double sheetM = g.k * std::cos(lat * kPiD / 180.0);   // (the sheet's height on the ground, in metres)
    if (sheetM < 150 || sheetM > 2.0e6) return 1e9;
    const double off = std::max({0.0, -u, u - 1}) + std::max({0.0, -v, v - 1});
    return off + 0.1 * std::hypot(u - 0.5, v - 0.5);
}
// ChartFox's transform_angle: its guide's formula takes cos() of it as it is (radians), though its documentation's example shows 181.1
// (degrees?). And pdf_page_rotation: on top of the page's own turn, or counting it. Every reading tried; the one putting the chart's
// airport on the chart kept (without the airport: radians where it can be, the rotation on top of the page's own)
GeoFit fitGeoRefs(const std::vector<GeoRef>& geos, int page, double ptW, double ptH, int ownTurns, bool havePos, double lat, double lon, int units) {
    GeoFit best;
    const int m = mainGeoRef(geos, page);
    if (m < 0 || ptW <= 0 || ptH <= 0) return best;
    const GeoRef& g0 = geos[(size_t)m];
    if (g0.autoPlaced) { best.turns = 0; best.radians = false; best.fits = true; best.score = 0; return best; }   // (XPTablet's own: as it is)
    const bool canRad = std::fabs(g0.angle) <= 2 * kPiD + 1e-6;
    best.radians = units >= 0 ? units == 1 : canRad;
    const int a = (((g0.pdfRotation / 90) % 4) + 4) % 4, b = (((g0.pdfRotation / 90 - ownTurns) % 4) + 4) % 4;
    best.turns = a;
    if (!havePos) return best;
    for (int ti = 0; ti < 2; ++ti) {
        const int turns = ti == 0 ? a : b;
        if (ti == 1 && b == a) break;
        for (int ri = 0; ri < 2; ++ri) {
            const bool rad = ri == 0;
            if (rad && !canRad) continue;
            if (units >= 0 && rad != (units == 1)) continue;
            GeoRef g = g0;
            if (rad) g.angle = g0.angle * 180.0 / kPiD;
            const double aspect = turns % 2 ? ptH / ptW : ptW / ptH;
            const double sc = airportScore(g, aspect, lat, lon) + (ti ? 0.001 : 0) + (rad ? 0 : 0.0005);   // (ties: the first readings)
            if (sc < best.score) { best.score = sc; best.turns = turns; best.radians = rad; }
        }
    }
    best.fits = best.score < 0.3;
    return best;
}
void anglesToDegrees(std::vector<GeoRef>& geos, bool radians) {
    if (radians) for (GeoRef& g : geos) if (!g.autoPlaced) g.angle = g.angle * 180.0 / kPiD;
}
}   // namespace chartfox
}   // namespace xpt
