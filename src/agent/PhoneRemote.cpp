#include "agent/PhoneRemote.h"
#include "agent/PhonePage.h"
#include <random>

namespace voxrack {
namespace {
using Str = juce::String;
using A = LiveAction;

std::optional<LiveCommand> parseAction (Str path)
{
    if (! path.startsWith ("/action/")) return {};
    const auto args = juce::StringArray::fromTokens (path.substring (8), "/", "");
    if (args.isEmpty()) return {};
    const auto a = Control::parse (args[0]);
    if (! a) return {};
    LiveCommand cmd { *a, 0, {} };
    if (*a == A::scene || *a == A::song)
    {
        if (args.size() != 2 || args[1].isEmpty() || args[1].length() > 6 || ! args[1].containsOnly ("0123456789")) return {};
        cmd.id = args[1];
    }
    else if (Control::continuous (*a))
    {
        if (args.size() != 2 || args[1].length() > 10 || ! args[1].containsOnly ("-0123456789.")) return {};
        auto number = args[1].substring (args[1].startsWithChar ('-') ? 1 : 0);
        if (number.isEmpty() || number.startsWithChar ('.') || number.endsWithChar ('.') ||
            number.containsChar ('-') || number.indexOfChar ('.') != number.lastIndexOfChar ('.')) return {};
        const auto v = juce::JSON::fromString (args[1]);
        if (! (v.isInt() || v.isDouble())) return {};
        cmd.value = static_cast<float> (v);
        if (! std::isfinite (cmd.value) || cmd.value < Control::min (*a) || cmd.value > Control::max (*a)) return {};
    }
    else if (args.size() != 1) return {};
    return cmd;
}
}
PhoneRemote::PhoneRemote() : Thread ("VoxRack phone remote") {}
PhoneRemote::~PhoneRemote() { stop(); }
bool PhoneRemote::local (Str ip)
{
    const juce::IPAddress a (ip);
    if (a.isIPv6 || a.toString() != ip) return false;
    const auto* p = a.address;
    return ip == "127.0.0.1" || p[0] == 10 || (p[0] == 192 && p[1] == 168) ||
           (p[0] == 172 && p[1] >= 16 && p[1] < 32);
}
bool PhoneRemote::start (Str ip)
{
    stop();
    if (! local (ip) || ! listener_.createListener (0, ip)) return false;
    port_ = listener_.getBoundPort();
    host_ = ip + ":" + Str (port_);
    rotate();
    if (port_ <= 0 || ! startThread()) { stop(); return false; }
    return true;
}
void PhoneRemote::stop()
{
    signalThreadShouldExit();
    listener_.close();
    stopThread (-1);
    const juce::ScopedLock lock (lock_);
    port_ = 0;
    queue_.clear();
    token_.clear();
    lastSeen_ = 0;
    state_ = "{}";
}
void PhoneRemote::rotate()
{
    std::random_device random;
    Str next;
    for (int i = 0; i < 16; ++i) next += "0123456789abcdef"[random() & 15u];
    const juce::ScopedLock lock (lock_);
    token_ = next;
    lastSeen_ = 0;
    queue_.clear();
}
Str PhoneRemote::code() const { const juce::ScopedLock lock (lock_); return token_; }
bool PhoneRemote::connected() const
{
    const juce::ScopedLock lock (lock_);
    return lastSeen_ > 0 && juce::Time::getMillisecondCounterHiRes() - lastSeen_ < 4000;
}
void PhoneRemote::publish (const juce::var& v)
{
    auto json = juce::JSON::toString (v, true);
    const juce::ScopedLock lock (lock_);
    state_.swapWith (json);
}
std::vector<LiveCommand> PhoneRemote::take()
{
    const juce::ScopedLock lock (lock_);
    std::vector<LiveCommand> batch;
    queue_.swap (batch);
    return batch;
}
void PhoneRemote::run()
{
    while (! threadShouldExit())
    {
        const int ready = listener_.waitUntilReady (true, 40);
        if (ready < 0) break;
        if (! ready) continue;
        std::unique_ptr<juce::StreamingSocket> client (listener_.waitForNextConnection());
        if (client) handle (*client);
    }
}
void PhoneRemote::handle (juce::StreamingSocket& client)
{
    const auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
    const auto deadline = now() + 1500;
    std::string raw;
    while (! threadShouldExit() && now() < deadline && raw.size() < 8192)
    {
        const int ready = client.waitUntilReady (true, 40);
        if (ready < 0) return;
        if (! ready) continue;
        char buf[1024];
        const int n = client.read (buf, sizeof (buf), false);
        if (n <= 0) return;
        raw.append (buf, static_cast<size_t> (n));
        if (raw.find ("\r\n\r\n") != std::string::npos) break;
    }
    if (! raw.ends_with ("\r\n\r\n") || raw.size() > 8192) return;
    for (const char c : raw) if (c <= 0) return;
    const auto lines = juce::StringArray::fromLines (Str::fromUTF8 (raw.c_str()));
    auto header = [&] (Str name)
    {
        for (auto& line : lines) if (line.startsWithIgnoreCase (name + ":")) return line.fromFirstOccurrenceOf (":", false, false).trim();
        return Str();
    };
    auto answer = [&] (Str status, const Str& body, bool html = false)
    {
        const auto message = "HTTP/1.1 " + status + "\r\nContent-Type: " + (html ? "text/html" : "application/json") +
            "; charset=utf-8\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n"
            "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'\r\n"
            "Connection: close\r\nContent-Length: " + Str (static_cast<int> (body.getNumBytesAsUTF8())) + "\r\n\r\n" + body;
        const auto* data = message.toRawUTF8();
        const int size = static_cast<int> (message.getNumBytesAsUTF8());
        for (int pos = 0; pos < size && now() < deadline && ! threadShouldExit();)
        {
            if (client.waitUntilReady (false, 40) != 1) continue;
            const int n = client.write (data+pos, std::min (size-pos, 4096));
            if (n <= 0) break;
            pos += n;
        }
    };
    auto origin = header ("Origin");
    if (header ("Host") != host_ || (origin.isNotEmpty() && origin != url())) return answer ("403 Forbidden", "{}");
    const auto request = juce::StringArray::fromTokens (lines[0], " ", "");
    if (request.size() != 3) return answer ("400 Bad Request", "{}");
    if (request[0] == "GET" && request[1] == "/") return answer ("200 OK", Str::fromUTF8 (phonePage), true);
    auto auth = header ("Authorization");
    Str status = "403 Forbidden", result = "{}";
    {
        const juce::ScopedLock lock (lock_);
        if (token_.isNotEmpty() && auth == "Bearer " + token_)
        {
            lastSeen_ = now();
            status = "400 Bad Request";
            if (request[0] == "GET" && request[1] == "/state") { status = "200 OK"; result = state_; }
            else if (request[0] == "POST")
                if (auto cmd = parseAction (request[1]))
                {
                    if (cmd->action == A::panic) queue_.clear();
                    if (queue_.size() >= 64) status = "429 Too Many Requests";
                    else { queue_.push_back (*cmd); status = "200 OK"; }
                }
        }
    }
    answer (status, result);
}
}
