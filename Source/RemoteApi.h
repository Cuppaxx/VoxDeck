#pragma once
#include <JuceHeader.h>
#include "Actions.h"
#include <atomic>
#include <map>

class Engine;

// LOCAL CONTROL API (Stream Deck plugin and friends): a small WebSocket server (RFC 6455) on 127.0.0.1 ONLY.
//  - off until the user ticks "Allow Stream Deck / remote control" in Settings > MIDI & remote
//  - the first message must be {"op":"auth","token":"..."}; a wrong token closes the connection
//  - JSON messages: list / get / set / trigger / subscribe (state changes + levels at 10 Hz) - see docs/control-api.md
// Socket threads only parse frames and check the token; every request that touches the app is handled on the MESSAGE thread.
class RemoteApi : private juce::Timer
{
public:
    explicit RemoteApi (Engine&);
    ~RemoteApi() override;

    bool enabled = false;                 // the user's switch (saved in the session)
    int port = 47800;
    juce::String token;                   // random, shown in Settings (message thread; socket threads use checkToken)
    bool checkToken (const juce::String& offered) const;

    bool start();                         // bind 127.0.0.1:port and listen. false = see lastError
    void stop();
    bool isRunning() const { return running.load(); }
    void setEnabled (bool);               // enabled + start / stop
    void setPort (int);                   // restarts if running
    juce::String newToken();              // replaces the token and drops every client
    juce::String status() const;          // "Listening on 127.0.0.1:47800 - 1 client"
    int clientCount() const;
    juce::String lastError;

    static juce::String generateToken();

    // one request -> reply text (empty = none). Message thread. Exposed so the protocol can be tested without a socket.
    struct Session : public juce::ReferenceCountedObject
    {
        using Ptr = juce::ReferenceCountedObjectPtr<Session>;
        juce::CriticalSection lock;
        juce::StringArray outbox;
        std::atomic<bool> closing { false }, authed { false };
        // message thread only
        bool subState = false, subLevels = false;
        juce::StringArray patterns;
        std::map<juce::String, double> lastState, lastLevels;
        void push (const juce::String& s) { const juce::ScopedLock sl (lock); if (! closing.load() && outbox.size() < 2000) outbox.add (s); }
    };
    juce::String process (Session&, const juce::var& request);

    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement*);

    // the wire format, public for the tests
    static juce::String sha1Base64 (const juce::String&);
    static bool tokensEqual (const juce::String& a, const juce::String& b);

private:
    JUCE_DECLARE_WEAK_REFERENCEABLE (RemoteApi)
    class Conn;
    class Acceptor;
    void timerCallback() override;
    void emit (Session&, const std::vector<Actions::Action>&, bool force);
    void addSession (Session::Ptr);
    void removeSession (Session*);

    Engine& engine;
    std::atomic<bool> running { false };
    std::unique_ptr<Acceptor> acceptor;
    juce::OwnedArray<Conn> conns;
    mutable juce::CriticalSection connLock, tokenLock;
    juce::Array<Session::Ptr> sessions;     // authenticated, for the 10 Hz push
    juce::int64 lastIdsHash = 0;
    friend class Conn;
    friend class Acceptor;
};
