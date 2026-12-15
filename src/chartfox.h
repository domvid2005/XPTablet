// ChartFox (chartfox.org): the pilot's own account, signed in with OAuth 2.0 (authorization code with PKCE: no client secret in the
// plugin), and its API v2: an airport's charts, grouped by type, and a chart's file. What is here does no network work of its own
// (the plugin's worker sends the requests): the sign-in's values and addresses, and ChartFox's answers read. Shared with the tests.
//
// The sign-in: the tablet's browser opens authorizeUrl(); ChartFox sends the pilot back to redirectUri() (this computer only,
// 127.0.0.1: a one-time listener, src/loopback.h) with a code; the code and the PKCE verifier are swapped for a token (tokenUrl()).
#pragma once
#include <string>
#include <vector>

namespace xpt {
namespace chartfox {

extern const char* const kClientId;   // the organisation's OAuth client (Alpine Aviation's XPTablet): public, not a secret
constexpr int kRedirectPort = 47621;  // the sign-in's return: http://127.0.0.1:47621/chartfox

std::string apiBase();                // https://api.chartfox.org
std::string redirectUri();
std::string scopes();                 // space-separated: what the tablet asks the pilot to allow

// PKCE (RFC 7636): a random verifier, kept until the code comes back; its S256 challenge goes in the sign-in's address
std::string randomUrlToken(size_t bytes);              // base64url of that many random bytes
std::string sha256(const std::string& data);           // the 32-byte digest
std::string base64url(const std::string& raw);         // no padding
std::string pkceChallenge(const std::string& verifier);
std::string urlEncode(const std::string& s);

std::string authorizeUrl(const std::string& state, const std::string& challenge);
std::string tokenUrl();
std::string codeForm(const std::string& code, const std::string& verifier);   // the token request's body (form-encoded)
std::string refreshForm(const std::string& refreshToken);

struct Token { bool ok = false; std::string access, refresh, error; long long expiresAt = 0; };   // expiresAt: seconds since 1970
Token readToken(const std::string& body, long long now);
std::string readUserName(const std::string& body);    // /v2/user: "First Last" ("" when not read)

// An airport's charts (/v2/airports/{icao}/charts/grouped)
enum Type { T_UNKNOWN = 0, T_GENERAL = 1, T_TEXTUAL = 2, T_GROUND = 3, T_SID = 4, T_STAR = 5, T_APPROACH = 6, T_TRANSITION = 7, T_BRIEFING = 99 };
struct Chart {
    std::string id, parentId, name, code;
    int type = 0;
    std::vector<std::string> runways, procs;   // its metadata: the runways it serves, the procedures it is ("CPT3F")
    bool geo = false;                          // geo-referenced (the aircraft can be drawn on it)
};
struct AirportCharts { bool ok = false; std::string icao, error; std::vector<Chart> charts; };
AirportCharts readGroupedCharts(const std::string& icao, const std::string& body);
std::string airportChartsUrl(const std::string& icao);

// A chart (/v2/charts/{id}): its file, and what must be shown with it
struct GeoRef { double tx = 0, ty = 0, k = 0, angle = 0; int pdfRotation = 0, page = 1; };
struct ChartFile {
    bool ok = false;
    std::string id, name, code, url, viewUrl, pdf, img, copyright, source, error;   // pdf, img: ChartFox's own copies ("" none)
    bool preauth = false;                      // its source wants a disclaimer accepted first: shown on chartfox.org instead
    std::vector<GeoRef> geo;
};
ChartFile readChart(const std::string& body);
std::string chartUrl(const std::string& id);
std::string bestFile(const ChartFile& c);      // the address to open: ChartFox's PDF, its picture, the chart's own, else chartfox.org's page

// The Charts page's tabs: 0 Ground, 1 SID, 2 STAR, 3 Approach (and transitions), 4 Other
int tabOf(int type);
// The chart is for this flight: it serves the runway, or is the procedure, planned ("" either: not asked)
bool forFlight(const Chart& c, const std::string& runway, const std::string& procedure);
// A runway as ChartFox names them ("09L" for "9L", "27" stays)
std::string runwayKey(const std::string& rwy);

}   // namespace chartfox
}   // namespace xpt
