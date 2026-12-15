// A one-time web listener on this computer only (127.0.0.1), for an OAuth sign-in's return (ChartFox's): the browser is sent to
// http://127.0.0.1:<port>/<path>?code=...&state=..., this takes that one request, answers it with a page ("Signed in: back to the
// tablet") and hands its path and query to the plugin. Nothing from another computer can reach it; it stops after that request, after
// 10 minutes, or when stopped. Its own thread: the plugin never waits on it.
#pragma once
#include <string>

namespace xpt {
namespace loopback {

bool start(int port, const std::string& pathPrefix, const std::string& page, std::string& error);   // false: the port could not be had
bool poll(std::string& target);   // the request that came ("/chartfox?code=...&state=..."), once
void stop();                      // stops listening (waits for its thread)
bool listening();

// A query's value ("code" in "/chartfox?code=ab%2Fc&state=x" gives "ab/c"), "" when not there
std::string queryValue(const std::string& target, const std::string& key);

}   // namespace loopback
}   // namespace xpt
