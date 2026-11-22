#include "RemoteApi.h"
#include "Engine.h"
#include <windows.h>
#include <bcrypt.h>
#pragma comment (lib, "bcrypt.lib")

using namespace juce;

namespace
{
    // ---- SHA-1 (only for the WebSocket handshake: Sec-WebSocket-Accept)
    String sha1Base64Impl (const String& text)
    {
        auto rol = [] (uint32 v, int b) { return (v << b) | (v >> (32 - b)); };
        uint32 h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
        std::string msg (text.toRawUTF8());
        const uint64 bits = (uint64) msg.size() * 8;
        msg.push_back ((char) 0x80);
        while (msg.size() % 64 != 56) msg.push_back (0);
        for (int i = 7; i >= 0; --i) msg.push_back ((char) ((bits >> (i * 8)) & 0xff));
        for (size_t off = 0; off < msg.size(); off += 64)
        {
            uint32 w[80];
            for (int i = 0; i < 16; ++i)
                w[i] = ((uint32) (uint8) msg[off + (size_t) i * 4] << 24) | ((uint32) (uint8) msg[off + (size_t) i * 4 + 1] << 16)
                     | ((uint32) (uint8) msg[off + (size_t) i * 4 + 2] << 8) | (uint32) (uint8) msg[off + (size_t) i * 4 + 3];
            for (int i = 16; i < 80; ++i) w[i] = rol (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
            uint32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
            for (int i = 0; i < 80; ++i)
            {
                uint32 f, k;
                if (i < 20)      { f = (b & c) | (~b & d);           k = 0x5A827999u; }
                else if (i < 40) { f = b ^ c ^ d;                    k = 0x6ED9EBA1u; }
                else if (i < 60) { f = (b & c) | (b & d) | (c & d);  k = 0x8F1BBCDCu; }
                else             { f = b ^ c ^ d;                    k = 0xCA62C1D6u; }
                const uint32 t = rol (a, 5) + f + e + k + w[i];
                e = d; d = c; c = rol (b, 30); b = a; a = t;
            }
            h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
        }
        uint8 out[20];
        for (int i = 0; i < 5; ++i) { out[i * 4] = (uint8) (h[i] >> 24); out[i * 4 + 1] = (uint8) (h[i] >> 16); out[i * 4 + 2] = (uint8) (h[i] >> 8); out[i * 4 + 3] = (uint8) h[i]; }
        return Base64::toBase64 (out, 20);
    }

    String compact (const var& v) { return JSON::toString (v, true); }
    DynamicObject* obj() { return new DynamicObject(); }

    bool matchesPattern (const StringArray& patterns, const String& id)
    {
        if (patterns.isEmpty()) return true;
        for (auto& p : patterns)
        {
            if (p.endsWithChar ('*')) { if (id.startsWith (p.dropLastCharacters (1))) return true; }
            else if (p == id) return true;
        }
        return false;
    }
}

String RemoteApi::sha1Base64 (const String& s) { return sha1Base64Impl (s); }

bool RemoteApi::tokensEqual (const String& a, const String& b)
{
    // no early exit: the time doesn't say how many characters matched
    const auto ua = a.toStdString(), ub = b.toStdString();
    unsigned diff = (unsigned) (ua.size() ^ ub.size());
    for (size_t i = 0; i < ua.size() && i < ub.size(); ++i) diff |= (unsigned) (ua[i] ^ ub[i]);
    return diff == 0;
}

String RemoteApi::generateToken()
{
    uint8 raw[16] {};
    if (BCryptGenRandom (nullptr, raw, (ULONG) sizeof (raw), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        Random::getSystemRandom().fillBitsRandomly (raw, sizeof (raw));
    return String::toHexString (raw, (int) sizeof (raw), 0).removeCharacters (" ");
}

//==============================================================================
// One WebSocket client. Reads frames, answers ping, checks the token; everything else goes to the message thread.
class RemoteApi::Conn : public Thread
{
public:
    Conn (RemoteApi& o, StreamingSocket* s) : Thread ("VoxDeck remote client"), owner (o), sock (s), session (new Session) {}
    ~Conn() override { signalThreadShouldExit(); stopThread (3000); }

    std::atomic<bool> finished { false };
    Session::Ptr session;

    void run() override
    {
        if (handshake()) loop();
        session->closing = true;
        owner.removeSession (session.get());
        sock->close();
        finished = true;
    }

private:
    RemoteApi& owner;
    std::unique_ptr<StreamingSocket> sock;
    MemoryBlock inbuf;
    String fragment;
    uint32 startMs = Time::getMillisecondCounter();

    bool readSome (int timeoutMs, char* dest, int cap, int& got)
    {
        got = 0;
        const int r = sock->waitUntilReady (true, timeoutMs);
        if (r < 0) return false;
        if (r == 0) return true;
        const int n = sock->read (dest, cap, false);
        if (n <= 0) return false;
        got = n;
        return true;
    }

    bool writeAll (const void* data, int len)
    {
        const char* p = static_cast<const char*> (data);
        const auto t0 = Time::getMillisecondCounter();
        while (len > 0 && ! threadShouldExit())
        {
            if (sock->waitUntilReady (false, 100) < 0) return false;
            const int n = sock->write (p, len);
            if (n < 0) return false;
            p += n; len -= n;
            if (n == 0 && Time::getMillisecondCounter() - t0 > 3000) return false;
        }
        return len == 0;
    }

    bool sendFrame (int opcode, const void* data, size_t len)
    {
        MemoryBlock f;
        const uint8 b0 = (uint8) (0x80 | opcode);
        f.append (&b0, 1);
        if (len < 126) { uint8 l = (uint8) len; f.append (&l, 1); }
        else if (len < 65536) { uint8 l[3] = { 126, (uint8) (len >> 8), (uint8) len }; f.append (l, 3); }
        else { uint8 l[9] = { 127, 0, 0, 0, 0, (uint8) (len >> 24), (uint8) (len >> 16), (uint8) (len >> 8), (uint8) len }; f.append (l, 9); }
        f.append (data, len);
        return writeAll (f.getData(), (int) f.getSize());
    }
    bool sendText (const String& s) { auto u = s.toStdString(); return sendFrame (0x1, u.data(), u.size()); }

    bool handshake()
    {
        std::string req;
        char buf[1024];
        while (req.find ("\r\n\r\n") == std::string::npos)
        {
            if (threadShouldExit() || Time::getMillisecondCounter() - startMs > 4000 || req.size() > 8192) return false;
            int n = 0;
            if (! readSome (50, buf, sizeof (buf), n)) return false;
            req.append (buf, (size_t) n);
        }
        StringArray lines = StringArray::fromLines (String (req));
        String key, host, upgrade, connection;
        for (int i = 1; i < lines.size(); ++i)
        {
            const auto name = lines[i].upToFirstOccurrenceOf (":", false, false).trim().toLowerCase();
            const auto val = lines[i].fromFirstOccurrenceOf (":", false, false).trim();
            if (name == "sec-websocket-key") key = val;
            else if (name == "host") host = val.toLowerCase();
            else if (name == "upgrade") upgrade = val.toLowerCase();
            else if (name == "connection") connection = val.toLowerCase();
        }
        // a web page can't reach us by a DNS-rebinding name: the Host has to be a loopback name
        const bool hostOk = host.startsWith ("127.0.0.1") || host.startsWith ("localhost") || host.startsWith ("[::1]");
        auto refuse = [this] (const char* status)
        {
            const std::string r = std::string ("HTTP/1.1 ") + status + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            writeAll (r.data(), (int) r.size());
            return false;
        };
        if (! lines[0].startsWith ("GET ")) return refuse ("405 Method Not Allowed");
        if (! hostOk) return refuse ("403 Forbidden");
        if (key.isEmpty() || upgrade != "websocket" || ! connection.contains ("upgrade")) return refuse ("426 Upgrade Required");
        const std::string resp = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "
                                 + sha1Base64Impl (key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").toStdString() + "\r\n\r\n";
        if (! writeAll (resp.data(), (int) resp.size())) return false;
        auto* o = obj();
        o->setProperty ("op", "hello"); o->setProperty ("app", "VoxDeck"); o->setProperty ("api", 1);
        o->setProperty ("version", JUCEApplicationBase::getInstance() != nullptr ? JUCEApplicationBase::getInstance()->getApplicationVersion() : String());
        o->setProperty ("authRequired", true);
        return sendText (compact (var (o)));
    }

    void flushOutbox()
    {
        StringArray out;
        { const ScopedLock sl (session->lock); out.swapWith (session->outbox); }
        for (auto& s : out) if (! sendText (s)) { session->closing = true; return; }
    }

    void loop()
    {
        char buf[4096];
        while (! threadShouldExit() && ! session->closing.load())
        {
            flushOutbox();
            if (session->closing.load()) break;
            if (! session->authed.load() && Time::getMillisecondCounter() - startMs > 5000) { break; }   // never said who it is
            int n = 0;
            if (! readSome (20, buf, sizeof (buf), n)) break;
            if (n > 0) inbuf.append (buf, (size_t) n);
            if (inbuf.getSize() > 2 * 1024 * 1024) break;
            if (! parseFrames()) break;
        }
        flushOutbox();   // e.g. the "bad token" reply
        uint8 close[2] = { 0x03, 0xE8 };
        sendFrame (0x8, close, 2);
    }

    bool parseFrames()
    {
        for (;;)
        {
            auto* d = static_cast<const uint8*> (inbuf.getData());
            const size_t have = inbuf.getSize();
            if (have < 2) return true;
            const int opcode = d[0] & 0x0f;
            const bool fin = (d[0] & 0x80) != 0, masked = (d[1] & 0x80) != 0;
            uint64 len = d[1] & 0x7f;
            size_t pos = 2;
            if (len == 126) { if (have < 4) return true; len = ((uint64) d[2] << 8) | d[3]; pos = 4; }
            else if (len == 127)
            {
                if (have < 10) return true;
                len = 0; for (int i = 0; i < 8; ++i) len = (len << 8) | d[2 + i];
                pos = 10;
            }
            if (! masked) return false;                // clients must mask (RFC 6455 5.1)
            if (len > 1024 * 1024) return false;
            if (have < pos + 4 + len) return true;
            uint8 mask[4] = { d[pos], d[pos + 1], d[pos + 2], d[pos + 3] };
            pos += 4;
            std::string payload ((size_t) len, '\0');
            for (size_t i = 0; i < (size_t) len; ++i) payload[i] = (char) (d[pos + i] ^ mask[i & 3]);
            inbuf.removeSection (0, pos + (size_t) len);

            if (opcode == 0x8) return false;                                       // close
            if (opcode == 0x9) { if (! sendFrame (0xA, payload.data(), payload.size())) return false; continue; }   // ping -> pong
            if (opcode == 0xA) continue;
            if (opcode == 0x1 || opcode == 0x0)
            {
                if (opcode == 0x1) fragment = String::fromUTF8 (payload.data(), (int) payload.size());
                else fragment += String::fromUTF8 (payload.data(), (int) payload.size());
                if (fin) { const auto text = fragment; fragment.clear(); if (! handleText (text)) return false; }
            }
        }
    }

    bool handleText (const String& text)
    {
        var req;
        if (JSON::parse (text, req).failed() || ! req.isObject())
        {
            auto* o = obj(); o->setProperty ("ok", false); o->setProperty ("error", "not a JSON object");
            session->push (compact (var (o)));
            return session->authed.load();
        }
        const String op = req["op"].toString();
        auto answer = [&] (bool ok, const String& err)
        {
            auto* o = obj(); o->setProperty ("op", op); if (req.hasProperty ("req")) o->setProperty ("req", req["req"]);
            o->setProperty ("ok", ok); if (err.isNotEmpty()) o->setProperty ("error", err);
            session->push (compact (var (o)));
        };
        if (! session->authed.load())
        {
            if (op == "auth" && owner.checkToken (req["token"].toString()))
            {
                session->authed = true;
                owner.addSession (session);
                auto* o = obj(); o->setProperty ("op", "auth"); if (req.hasProperty ("req")) o->setProperty ("req", req["req"]);
                o->setProperty ("ok", true); o->setProperty ("api", 1);
                session->push (compact (var (o)));
                return true;
            }
            Thread::sleep (300);   // slow down guessing
            answer (false, op == "auth" ? "bad token" : "auth required");
            return false;          // and hang up
        }
        if (op == "ping") { auto* o = obj(); o->setProperty ("op", "pong"); if (req.hasProperty ("req")) o->setProperty ("req", req["req"]); session->push (compact (var (o))); return true; }
        WeakReference<RemoteApi> weak (&owner);
        Session::Ptr s = session;
        MessageManager::callAsync ([weak, s, req]
        {
            if (weak == nullptr || s->closing.load()) return;
            const auto reply = weak->process (*s, req);
            if (reply.isNotEmpty()) s->push (reply);
        });
        return true;
    }
};

//==============================================================================
class RemoteApi::Acceptor : public Thread
{
public:
    Acceptor (RemoteApi& o) : Thread ("VoxDeck remote listener"), owner (o) {}
    ~Acceptor() override { signalThreadShouldExit(); stopThread (3000); }
    StreamingSocket listener;
    void run() override
    {
        while (! threadShouldExit())
        {
            if (listener.waitUntilReady (true, 200) != 1) continue;
            std::unique_ptr<StreamingSocket> s (listener.waitForNextConnection());
            if (s == nullptr) continue;
            const ScopedLock sl (owner.connLock);
            for (int i = owner.conns.size(); --i >= 0;) if (owner.conns[i]->finished.load()) owner.conns.remove (i);
            if (owner.conns.size() >= 8) continue;   // too many: the socket closes as `s` goes out of scope
            auto* c = new Conn (owner, s.release());
            owner.conns.add (c);
            c->startThread();
        }
    }
private:
    RemoteApi& owner;
};

//==============================================================================
RemoteApi::RemoteApi (Engine& e) : engine (e) { token = generateToken(); }
RemoteApi::~RemoteApi() { stop(); }

bool RemoteApi::start()
{
    stop();
    lastError.clear();
    if (port < 1024 || port > 65535) { lastError = "port must be 1024-65535"; return false; }
    auto a = std::make_unique<Acceptor> (*this);
    // 127.0.0.1 only. Never an empty host (that binds every network card).
    if (! a->listener.createListener (port, "127.0.0.1")) { lastError = "port " + String (port) + " is in use"; return false; }
    acceptor = std::move (a);
    acceptor->startThread();
    running = true;
    startTimer (100);
    return true;
}

void RemoteApi::stop()
{
    stopTimer();
    running = false;
    acceptor.reset();
    {
        const ScopedLock sl (connLock);
        for (auto* c : conns) { c->session->closing = true; c->signalThreadShouldExit(); }
    }
    {
        // joined outside the lock: a finishing thread takes it (removeSession)
        OwnedArray<Conn> dying;
        { const ScopedLock sl (connLock); dying.swapWith (conns); sessions.clear(); }
        dying.clear();
    }
}

void RemoteApi::setEnabled (bool on)
{
    enabled = on;
    if (on) start(); else stop();
    engine.markDirty();
}

void RemoteApi::setPort (int p)
{
    port = jlimit (1024, 65535, p);
    if (isRunning()) start();
    engine.markDirty();
}

bool RemoteApi::checkToken (const String& offered) const
{
    const ScopedLock sl (tokenLock);
    return token.isNotEmpty() && tokensEqual (offered, token);
}

String RemoteApi::newToken()
{
    { const ScopedLock sl (tokenLock); token = generateToken(); }
    if (isRunning()) start();   // drops every connection that used the old one
    engine.markDirty();
    return token;
}

int RemoteApi::clientCount() const
{
    const ScopedLock sl (connLock);
    int n = 0;
    for (auto* c : conns) if (! c->finished.load() && c->session->authed.load()) ++n;
    return n;
}

String RemoteApi::status() const
{
    if (! enabled) return "Off";
    if (! isRunning()) return lastError.isNotEmpty() ? "Not running: " + lastError : String ("Not running");
    const int n = clientCount();
    return "Listening on 127.0.0.1:" + String (port) + " - " + String (n) + (n == 1 ? " client" : " clients");
}

void RemoteApi::addSession (Session::Ptr s) { const ScopedLock sl (connLock); sessions.addIfNotAlreadyThere (s); }
void RemoteApi::removeSession (Session* s) { const ScopedLock sl (connLock); sessions.removeFirstMatchingValue (s); }

//==============================================================================
String RemoteApi::process (Session& s, const var& req)
{
    const String op = req["op"].toString();
    auto base = [&] (bool ok)
    {
        auto* o = obj();
        o->setProperty ("op", op);
        if (req.hasProperty ("req")) o->setProperty ("req", req["req"]);
        o->setProperty ("ok", ok);
        return o;
    };
    auto fail = [&] (const String& msg) { auto* o = base (false); o->setProperty ("error", msg); return compact (var (o)); };
    auto& reg = engine.actions;

    if (op == "info")
    {
        auto* o = base (true);
        o->setProperty ("app", "VoxDeck"); o->setProperty ("api", 1);
        o->setProperty ("version", JUCEApplicationBase::getInstance() != nullptr ? JUCEApplicationBase::getInstance()->getApplicationVersion() : String());
        return compact (var (o));
    }
    if (op == "list")
    {
        Array<var> arr;
        const auto group = req["group"].toString();
        for (auto& a : reg.list()) if (group.isEmpty() || a.group == group) arr.add (a.describe());
        auto* o = base (true);
        o->setProperty ("actions", arr);
        return compact (var (o));
    }
    if (op == "get")
    {
        auto* vals = obj();
        StringArray ids;
        if (auto* a = req["ids"].getArray()) for (auto& v : *a) ids.add (v.toString());
        else if (req["id"].toString().isNotEmpty()) ids.add (req["id"].toString());
        for (auto& a : reg.list())
            if (a.get && (ids.isEmpty() || ids.contains (a.id))) vals->setProperty (a.id, a.get());
        auto* o = base (true);
        o->setProperty ("values", var (vals));
        return compact (var (o));
    }
    if (op == "set" || op == "trigger")
    {
        const auto id = req["id"].toString();
        bool ok = false;
        if (op == "trigger") ok = reg.trigger (id);
        else if (req.hasProperty ("normalized")) ok = reg.setNormalised (id, (double) req["normalized"]);
        else
        {
            const var v = req["value"];
            if (v.isString() && v.toString().equalsIgnoreCase ("toggle")) ok = reg.trigger (id);
            else if (v.isString()) ok = reg.setValue (id, (v.toString().equalsIgnoreCase ("on") || v.toString().equalsIgnoreCase ("true")) ? 1.0 : v.toString().getDoubleValue());
            else if (v.isBool()) ok = reg.setValue (id, (bool) v ? 1.0 : 0.0);
            else if (v.isInt() || v.isInt64() || v.isDouble()) ok = reg.setValue (id, (double) v);
            else { reg.lastError = "missing value"; }
        }
        if (! ok) return fail (reg.lastError.isNotEmpty() ? reg.lastError : String ("failed"));
        auto* o = base (true);
        o->setProperty ("id", id);
        double now = 0.0;
        if (reg.getValue (id, now)) o->setProperty ("value", now);
        return compact (var (o));
    }
    if (op == "subscribe")
    {
        s.patterns.clear();
        if (auto* a = req["ids"].getArray()) for (auto& v : *a) s.patterns.add (v.toString());
        s.subState = req.hasProperty ("state") ? (bool) req["state"] : true;
        s.subLevels = req.hasProperty ("levels") ? (bool) req["levels"] : false;
        s.push (compact (var (base (true))));
        emit (s, reg.list(), true);   // the ok first, then the full picture
        return {};
    }
    if (op == "unsubscribe")
    {
        s.subState = s.subLevels = false;
        s.lastState.clear(); s.lastLevels.clear();
        return compact (var (base (true)));
    }
    return fail ("unknown op '" + op + "'");
}

void RemoteApi::emit (Session& s, const std::vector<Actions::Action>& list, bool force)
{
    if (! s.subState && ! s.subLevels) return;
    if (force) { s.lastState.clear(); s.lastLevels.clear(); }
    auto* changes = obj();
    auto* levels = obj();
    bool any = false, anyLevel = false;
    for (auto& a : list)
    {
        if (! a.get) continue;
        if (a.kind == Actions::Kind::Meter)
        {
            if (! s.subLevels) continue;
            const double v = std::round (a.get() * 10.0) / 10.0;
            auto it = s.lastLevels.find (a.id);
            if (it == s.lastLevels.end() || std::abs (it->second - v) >= 0.5) { s.lastLevels[a.id] = v; levels->setProperty (a.id, v); anyLevel = true; }
        }
        else if (s.subState && matchesPattern (s.patterns, a.id))
        {
            const double v = a.get();
            auto it = s.lastState.find (a.id);
            if (it == s.lastState.end() || std::abs (it->second - v) > 1.0e-4) { s.lastState[a.id] = v; changes->setProperty (a.id, v); any = true; }
        }
    }
    if (any)      { auto* o = obj(); o->setProperty ("op", "event"); o->setProperty ("changes", var (changes)); s.push (compact (var (o))); } else delete changes;
    if (anyLevel) { auto* o = obj(); o->setProperty ("op", "levels"); o->setProperty ("values", var (levels)); s.push (compact (var (o))); } else delete levels;
}

void RemoteApi::timerCallback()
{
    Array<Session::Ptr> copy;
    { const ScopedLock sl (connLock); copy = sessions; }
    if (copy.isEmpty()) return;
    const auto list = engine.actions.list();
    // pads / scenes came or went: tell the clients to ask for the list again
    String ids; for (auto& a : list) ids << a.id << "|";
    const auto h = ids.hashCode64();
    const bool changed = lastIdsHash != 0 && h != lastIdsHash;
    lastIdsHash = h;
    for (auto& s : copy)
    {
        if (s->closing.load()) continue;
        if (changed) { auto* o = obj(); o->setProperty ("op", "actions-changed"); s->push (compact (var (o))); }
        emit (*s, list, false);
    }
}

//==============================================================================
std::unique_ptr<XmlElement> RemoteApi::toXml() const
{
    auto x = std::make_unique<XmlElement> ("Remote");
    x->setAttribute ("enabled", enabled);
    x->setAttribute ("port", port);
    x->setAttribute ("token", token);
    return x;
}

void RemoteApi::fromXml (const XmlElement* x)
{
    if (x == nullptr) return;
    port = jlimit (1024, 65535, x->getIntAttribute ("port", 47800));
    if (x->getStringAttribute ("token").length() >= 16) { const ScopedLock sl (tokenLock); token = x->getStringAttribute ("token"); }
    const bool on = x->getBoolAttribute ("enabled", false);
    enabled = on;
    if (on && ! Engine::noInputs && ! Engine::safeOutputs) start(); else if (! on) stop();
}
