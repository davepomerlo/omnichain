#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <memory>

// Optional TONE3000 tone picker ("Powered by TONE3000", https://www.tone3000.com).
//
// Nothing here runs unless you ask for it. "Pick a tone on TONE3000" opens TONE3000's own tone picker in your web
// browser (OAuth 2.0 + PKCE, the flow TONE3000 documents for desktop apps). You sign in there, on tone3000.com:
// OmniChain never sees your password. When you pick a tone, TONE3000 sends the browser back to a one-time address on
// this computer (http://127.0.0.1:<port>/callback); OmniChain then downloads that tone's files, for you only, into your
// own Documents folders (OmniChain NAM Models / OmniChain IRs > TONE3000 > Amps, Pedals, ...). After that they play
// offline like any other file. No token is saved: each pick signs in afresh in the browser.
//
// All network work runs on a background thread, never the audio thread. The OAuth helpers are adapted from
// TONE3000's MIT-licensed JUCE example (github.com/tone-3000/t3k-api, Copyright (c) 2026 TONE3000).
namespace oc_t3k
{
// The publishable TONE3000 key this build was made with ("" = feature not built in). Not a secret: TONE3000 says
// publishable keys are meant to ship inside apps.
juce::String clientId();
// Built in (a key is set) and on a platform whose JUCE networking does HTTPS (Windows, macOS)
bool isBuiltIn();
// isBuiltIn() and not switched off in the settings menu
bool isEnabled();
void setEnabled (bool on);

// ---- small pure helpers (tested in HostTest) ----
struct Pkce { juce::String verifier, challenge, state; static Pkce generate(); static juce::String challengeFor (const juce::String& verifier); };
juce::URL authorizeUrl (const juce::String& clientId, const juce::String& redirectUri, const Pkce&, bool nam);
struct Callback
{
    juce::String code, state, error, toneId;
    bool canceled = false;
    static Callback parse (const juce::String& queryOrTarget);
};
juce::String gearFolderName (const juce::String& gear);           // "pedal" -> "Pedals", "amp-cab" -> "Full rigs", ...
juce::String safeName (const juce::String& s);                    // usable as a file or folder name everywhere
// Where a downloaded file goes: <Documents>/OmniChain NAM Models|OmniChain IRs/TONE3000/<gear>/<title - creator>/
juce::File destinationFolder (const juce::var& tone, bool namFile, int toneId);

struct Result
{
    bool ok = false, canceled = false;
    juce::String message;                // what went wrong, in plain words
    juce::String toneTitle, toneUrl;
    juce::Array<juce::File> files;       // downloaded (or already there), .nam first if any
};

// One pick-and-download at a time. Owned by the processor so a download finishes even if the editor closes.
class Picker : private juce::Thread
{
public:
    Picker();
    ~Picker() override;

    // Opens the picker in the browser (NAM captures or IRs). Returns false (and says why) if it couldn't start.
    // progress and done are called on the message thread; done exactly once unless the Picker is destroyed first.
    bool start (bool nam, std::function<void (const juce::String&)> progress, std::function<void (const Result&)> done,
                juce::String& whyNot);
    void cancel();
    bool isBusy() const { return isThreadRunning(); }

    // tests: replace the browser launch, and the key
    std::function<void (const juce::URL&)> openUrl;
    juce::String clientIdOverride;
    int timeoutMs = 10 * 60 * 1000;      // stop waiting for the browser after 10 minutes

private:
    void run() override;
    bool waitForCallback (Callback& cb);
    Result download (const juce::String& code, int toneId);
    void post (std::function<void()> f);
    void say (const juce::String& s);

    juce::StreamingSocket listener;
    juce::String redirectUri, key;
    Pkce pkce;
    bool namMode = true;
    std::function<void (const juce::String&)> onProgress;
    std::function<void (const Result&)> onDone;
    std::shared_ptr<std::atomic<bool>> alive;
};
}
