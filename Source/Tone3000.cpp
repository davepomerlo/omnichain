#include "Tone3000.h"
#include "PluginProcessor.h"

#ifndef OMNICHAIN_T3K_CLIENT_ID
 #define OMNICHAIN_T3K_CLIENT_ID ""
#endif

using namespace juce;

namespace oc_t3k
{
static const char* kOrigin = "https://www.tone3000.com";

String clientId() { return String (OMNICHAIN_T3K_CLIENT_ID).trim(); }

bool isBuiltIn()
{
   #if JUCE_WINDOWS || JUCE_MAC
    return clientId().isNotEmpty();
   #else
    return false;   // Linux builds have JUCE_USE_CURL=0, so no HTTPS: use the browser + Downloads inbox there
   #endif
}

bool isEnabled() { return isBuiltIn() && OmniChainProcessor::getGlobalSetting ("tone3000Online") != "0"; }
void setEnabled (bool on) { OmniChainProcessor::setGlobalSetting ("tone3000Online", on ? "1" : "0"); }

// ------------------------------------------------------------------ OAuth helpers (after TONE3000's MIT example)
static String base64Url (const void* data, size_t size)
{
    return Base64::toBase64 (data, size).replaceCharacter ('+', '-').replaceCharacter ('/', '_').removeCharacters ("=");
}

static String randomUrlSafe (int numBytes)
{
    Random r (Random::getSystemRandom().nextInt64() ^ Time::getHighResolutionTicks() ^ Time::currentTimeMillis());
    MemoryBlock b ((size_t) numBytes);
    for (size_t i = 0; i < b.getSize(); ++i) b[i] = (char) r.nextInt (256);
    return base64Url (b.getData(), b.getSize());
}

String Pkce::challengeFor (const String& verifier)
{
    SHA256 hash (verifier.toRawUTF8(), verifier.getNumBytesAsUTF8());
    const auto raw = hash.getRawData();
    return base64Url (raw.getData(), raw.getSize());
}

Pkce Pkce::generate()
{
    Pkce p;
    p.verifier = randomUrlSafe (32);                        // 43 characters
    p.challenge = challengeFor (p.verifier);
    p.state = randomUrlSafe (16);
    return p;
}

URL authorizeUrl (const String& id, const String& redirectUri, const Pkce& pkce, bool nam)
{
    return URL (String (kOrigin) + "/api/v1/oauth/authorize")
        .withParameter ("client_id", id)
        .withParameter ("redirect_uri", redirectUri)
        .withParameter ("response_type", "code")
        .withParameter ("code_challenge", pkce.challenge)
        .withParameter ("code_challenge_method", "S256")
        .withParameter ("state", pkce.state)
        .withParameter ("prompt", "select_tone")
        .withParameter ("format", nam ? "nam" : "ir")
        .withParameter ("preview", "true");
}

Callback Callback::parse (const String& queryOrTarget)
{
    auto q = queryOrTarget.containsChar ('?') ? queryOrTarget.fromFirstOccurrenceOf ("?", false, false) : queryOrTarget;
    q = q.upToFirstOccurrenceOf ("#", false, false);
    Callback cb;
    for (auto& pair : StringArray::fromTokens (q, "&", {}))
    {
        const auto k = URL::removeEscapeChars (pair.upToFirstOccurrenceOf ("=", false, false));
        const auto v = URL::removeEscapeChars (pair.fromFirstOccurrenceOf ("=", false, false).replaceCharacter ('+', ' '));
        if (k == "code") cb.code = v;
        else if (k == "state") cb.state = v;
        else if (k == "error") cb.error = v;
        else if (k == "tone_id") cb.toneId = v;
        else if (k == "canceled") cb.canceled = (v == "true");
    }
    return cb;
}

String gearFolderName (const String& gear)
{
    if (gear == "amp") return "Amps";
    if (gear == "amp-cab" || gear == "full-rig") return "Full rigs";
    if (gear == "pedal") return "Pedals";
    if (gear == "outboard") return "Outboard";
    if (gear == "cab" || gear == "ir") return "Cabinets";
    if (gear == "space") return "Spaces";
    if (gear == "experimental") return "Experimental";
    return "Other";
}

String safeName (const String& s)
{
    auto n = File::createLegalFileName (s.trim()).replaceCharacters ("\r\n\t", "   ").trim();
    while (n.endsWithChar ('.')) n = n.dropLastCharacters (1).trim();     // Windows dislikes trailing dots
    if (n.length() > 80) n = n.substring (0, 80).trim();
    return n.isEmpty() ? String ("Untitled") : n;
}

static String creatorOf (const var& tone)
{
    const auto u = tone.getProperty ("user", var());
    auto n = u.getProperty ("username", var()).toString();
    if (n.isEmpty()) n = u.getProperty ("display_name", var()).toString();
    return n;
}

File destinationFolder (const var& tone, bool namFile, int toneId)
{
    auto title = tone.getProperty ("title", var()).toString();
    if (title.isEmpty()) title = "Tone " + String (toneId);
    const auto by = creatorOf (tone);
    return OmniChainProcessor::getContentFolder (namFile).getChildFile ("TONE3000")
        .getChildFile (gearFolderName (tone.getProperty ("gear", var()).toString()))
        .getChildFile (safeName (by.isNotEmpty() ? title + " - " + by : title));
}

// ------------------------------------------------------------------ HTTP (worker thread only)
namespace
{
struct Http { int status = 0; MemoryBlock body; String error; bool ok() const { return error.isEmpty() && status >= 200 && status < 300; } };

Http request (Thread& t, const String& url, const String& headers, const String& postBody = {}, int64 maxBytes = 4 << 20)
{
    Http r;
    URL u (url);
    if (postBody.isNotEmpty()) u = u.withPOSTData (postBody);
    const auto opts = URL::InputStreamOptions (URL::ParameterHandling::inAddress)
                          .withHttpRequestCmd (postBody.isNotEmpty() ? "POST" : "GET")
                          .withExtraHeaders (headers)
                          .withConnectionTimeoutMs (20000)
                          .withNumRedirectsToFollow (5)
                          .withStatusCode (&r.status);
    auto in = u.createInputStream (opts);
    if (in == nullptr)
    {
        if (r.status == 0) r.error = "OmniChain couldn't reach tone3000.com. Check your internet connection.";
        return r;
    }
    MemoryOutputStream out (r.body, false);
    char buf[16384];
    for (;;)
    {
        if (t.threadShouldExit()) { r.error = "Canceled."; return r; }
        const auto n = in->read (buf, (int) sizeof (buf));
        if (n <= 0) break;
        out.write (buf, (size_t) n);
        if ((int64) out.getDataSize() > maxBytes) { r.error = "The file is unexpectedly large, so it was skipped."; return r; }
    }
    out.flush();
    return r;
}

var json (const Http& h) { return JSON::parse (h.body.toString()); }

String formEncode (const StringPairArray& p)
{
    StringArray parts;
    for (auto& k : p.getAllKeys()) parts.add (URL::addEscapeChars (k, true) + "=" + URL::addEscapeChars (p[k], true));
    return parts.joinIntoString ("&");
}

String landingPage (const String& title, const String& msg)
{
    return "<!doctype html><html><head><meta charset=\"utf-8\"><title>OmniChain</title>"
           "<style>body{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;background:#16181c;"
           "color:#eee;font:16px/1.5 -apple-system,Segoe UI,Helvetica,Arial,sans-serif}main{text-align:center;padding:32px}"
           "h1{font-size:22px;margin:0 0 8px}p{margin:0;opacity:.75}</style></head><body><main><h1>" + title + "</h1><p>" + msg
           + "</p><p style=\"margin-top:18px;font-size:13px\">Powered by <a style=\"color:#9cf\" href=\"https://www.tone3000.com\">TONE3000</a></p>"
             "</main></body></html>";
}

bool supportedFile (const String& ext) { return ext == ".nam" || ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac"; }
}

// ------------------------------------------------------------------ Picker
Picker::Picker() : Thread ("OmniChain TONE3000"), alive (std::make_shared<std::atomic<bool>> (true)) {}

Picker::~Picker()
{
    alive->store (false);
    cancel();
}

void Picker::cancel()
{
    signalThreadShouldExit();
    listener.close();
    stopThread (25000);
}

void Picker::post (std::function<void()> f)
{
    MessageManager::callAsync ([a = alive, f = std::move (f)] { if (a->load()) f(); });
}

void Picker::say (const String& s)
{
    if (onProgress) post ([cb = onProgress, s] { cb (s); });
}

bool Picker::start (bool nam, std::function<void (const String&)> progress, std::function<void (const Result&)> done, String& whyNot)
{
    if (isThreadRunning()) cancel();      // a newer pick replaces one still waiting in the browser
    key = clientIdOverride.isNotEmpty() ? clientIdOverride : clientId();
    if (key.isEmpty()) { whyNot = "This build of OmniChain has no TONE3000 key."; return false; }
    listener.close();
    if (! listener.createListener (0, "127.0.0.1") || listener.getBoundPort() <= 0)
    {
        listener.close();
        whyNot = "OmniChain couldn't open a local address for TONE3000 to send you back to.";
        return false;
    }
    redirectUri = "http://127.0.0.1:" + String (listener.getBoundPort()) + "/callback";
    pkce = Pkce::generate();
    namMode = nam;
    onProgress = std::move (progress);
    onDone = std::move (done);
    const auto url = authorizeUrl (key, redirectUri, pkce, nam);
    if (openUrl) openUrl (url); else url.launchInDefaultBrowser();
    startThread();
    return true;
}

bool Picker::waitForCallback (Callback& cb)
{
    const auto deadline = Time::getMillisecondCounter() + (uint32) timeoutMs;
    while (! threadShouldExit() && Time::getMillisecondCounter() < deadline)
    {
        if (listener.waitUntilReady (true, 250) != 1) continue;
        std::unique_ptr<StreamingSocket> c (listener.waitForNextConnection());
        if (c == nullptr || threadShouldExit()) continue;

        MemoryOutputStream head;
        char buf[1024];
        while (! head.toString().contains ("\r\n\r\n") && head.getDataSize() < 16 * 1024)
        {
            if (c->waitUntilReady (true, 2000) != 1) break;
            const auto n = c->read (buf, (int) sizeof (buf), false);
            if (n <= 0) break;
            head.write (buf, (size_t) n);
        }
        const auto line = head.toString().upToFirstOccurrenceOf ("\r\n", false, false);
        const auto target = line.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
        const auto path = target.upToFirstOccurrenceOf ("?", false, false);

        String status = "404 Not Found", html;
        bool finished = false;
        if (line.startsWith ("GET ") && path == "/callback")
        {
            const auto got = Callback::parse (target);
            if (got.state == pkce.state)
            {
                cb = got;
                finished = true;
                status = "200 OK";
                html = got.canceled || got.error.isNotEmpty() || got.code.isEmpty()
                     ? landingPage ("Nothing picked", "You can close this tab and go back to OmniChain.")
                     : landingPage ("Got it", "OmniChain is downloading your tone. You can close this tab.");
            }
            else { status = "400 Bad Request"; html = landingPage ("This link has expired", "Start again from OmniChain's Load menu."); }
        }
        String resp;
        resp << "HTTP/1.1 " << status << "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " << (int) html.getNumBytesAsUTF8()
             << "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" << html;
        c->write (resp.toRawUTF8(), (int) resp.getNumBytesAsUTF8());
        c->close();
        if (finished) return true;
    }
    return false;
}

void Picker::run()
{
    Callback cb;
    Result res;
    const bool got = waitForCallback (cb);
    listener.close();                          // one redirect per pick; nothing listens after this
    if (threadShouldExit()) return;            // canceled or replaced: say nothing
    if (! got) { res.canceled = true; res.message = "Nothing was picked on TONE3000 in time."; }
    else if (cb.canceled) res.canceled = true;
    else if (cb.error.isNotEmpty()) res.message = "TONE3000 said: " + cb.error;
    else if (cb.code.isEmpty() || cb.toneId.getIntValue() <= 0) res.message = "TONE3000 didn't say which tone you picked.";
    else res = download (cb.code, cb.toneId.getIntValue());
    if (threadShouldExit()) return;
    if (onDone) post ([d = onDone, res] { d (res); });
}

Result Picker::download (const String& code, int toneId)
{
    Result res;
    res.toneUrl = String (kOrigin) + "/tones/" + String (toneId);

    // 1. the one-time code -> an access token for this pick only (kept in memory, then forgotten)
    say ("Signing in to TONE3000...");
    StringPairArray form;
    form.set ("grant_type", "authorization_code");
    form.set ("code", code);
    form.set ("code_verifier", pkce.verifier);
    form.set ("redirect_uri", redirectUri);
    form.set ("client_id", key);
    const auto tok = request (*this, String (kOrigin) + "/api/v1/oauth/token",
                              "Content-Type: application/x-www-form-urlencoded\r\nAccept: application/json", formEncode (form));
    const auto token = tok.ok() ? json (tok).getProperty ("access_token", var()).toString() : String();
    if (token.isEmpty())
    {
        res.message = tok.error.isNotEmpty() ? tok.error : "TONE3000 didn't accept the sign-in (HTTP " + String (tok.status) + ").";
        return res;
    }
    const String auth = "Authorization: Bearer " + token + "\r\nAccept: application/json";

    // 2. the tone's name, creator, gear and licence (used for the folder and the info file; not essential)
    const auto toneHttp = request (*this, String (kOrigin) + "/api/v1/tones/" + String (toneId), auth);
    var tone = toneHttp.ok() ? json (toneHttp) : var();
    if (! tone.isObject()) tone = var (new DynamicObject());
    res.toneTitle = tone.getProperty ("title", var()).toString();
    if (res.toneTitle.isEmpty()) res.toneTitle = "Tone " + String (toneId);
    if (tone.getProperty ("url", var()).toString().startsWith ("https://")) res.toneUrl = tone.getProperty ("url", var()).toString();

    // 3. its model / IR files: A1 + custom by default, plus A2 (OmniChain runs both)
    say ("Getting the file list for \"" + res.toneTitle + "\"...");
    Array<var> models;
    Array<int> seen;
    for (auto* arch : { "", "2" })
    {
        for (int page = 1; page <= 3 && ! threadShouldExit(); ++page)
        {
            String url = String (kOrigin) + "/api/v1/models?tone_id=" + String (toneId) + "&page=" + String (page) + "&page_size=100";
            if (*arch) url << "&architecture=" << arch;
            const auto h = request (*this, url, auth);
            if (! h.ok())
            {
                if (models.isEmpty() && *arch == 0)
                {
                    res.message = h.error.isNotEmpty() ? h.error : "TONE3000 didn't send the file list (HTTP " + String (h.status) + ").";
                    return res;
                }
                break;
            }
            const auto body = json (h);
            if (auto* arr = body.getProperty ("data", var()).getArray())
                for (auto& m : *arr)
                {
                    const int id = (int) m.getProperty ("id", 0);
                    if (! seen.contains (id)) { seen.add (id); models.add (m); }
                }
            if (page >= (int) body.getProperty ("total_pages", 1)) break;
        }
    }
    if (models.isEmpty()) { res.message = "This tone has no files OmniChain can load."; return res; }

    // 4. download each file (for you only) into your own folders
    Array<File> folders;
    int n = 0, failed = 0;
    for (auto& m : models)
    {
        if (threadShouldExit()) return res;
        const auto modelUrl = m.getProperty ("model_url", var()).toString();
        if (! modelUrl.startsWith ("https://")) { ++failed; continue; }
        // the token only ever goes to TONE3000 itself
        const auto host = URL (modelUrl).getDomain().toLowerCase();
        const bool ours = host == "tone3000.com" || host.endsWith (".tone3000.com");
        auto fileName = URL (modelUrl).getSubPath().fromLastOccurrenceOf ("/", false, false);
        auto ext = fileName.contains (".") ? fileName.fromLastOccurrenceOf (".", true, false).toLowerCase() : String (namMode ? ".nam" : ".wav");
        if (! supportedFile (ext)) continue;
        auto name = m.getProperty ("name", var()).toString();
        if (name.isEmpty()) name = fileName.upToLastOccurrenceOf (".", false, false);
        const bool namFile = ext == ".nam";
        const auto dir = destinationFolder (tone, namFile, toneId);
        auto target = dir.getChildFile (safeName (name) + ext);
        ++n;
        say ("Downloading " + String (n) + " of " + String (models.size()) + ": " + target.getFileName());
        if (! (target.existsAsFile() && target.getSize() > 0))
        {
            // model_url only works with this pick's token, for tones you can access (TONE3000's rules)
            const auto h = request (*this, modelUrl, ours ? "Authorization: Bearer " + token : String(), {}, (int64) 200 << 20);
            if (! h.ok() || h.body.getSize() == 0 || ! dir.createDirectory() || ! target.replaceWithData (h.body.getData(), h.body.getSize()))
            {
                ++failed;
                continue;
            }
        }
        folders.addIfNotAlreadyThere (dir);
        if (namFile) res.files.insert (0, target); else res.files.add (target);
    }
    if (res.files.isEmpty())
    {
        res.message = failed > 0 ? "TONE3000 didn't let OmniChain download the files. You can download them by hand on the tone's page."
                                 : "This tone has no files OmniChain can load.";
        return res;
    }

    // keep the creator's name and licence next to the files, as TONE3000 and the creator ask
    for (auto& dir : folders)
    {
        String info;
        info << res.toneTitle << "\n"
             << "Creator: " << creatorOf (tone) << "\n"
             << "Licence: " << tone.getProperty ("license", var()).toString().toUpperCase() << "\n"
             << "Page: " << res.toneUrl << "\n\n"
             << "Downloaded from TONE3000 (https://www.tone3000.com) for your own use with OmniChain.\n"
             << "To share this tone, share the link above rather than the files.\n";
        dir.getChildFile ("About this tone.txt").replaceWithText (info);
    }
    res.ok = true;
    if (failed > 0) res.message = String (failed) + " file" + (failed == 1 ? "" : "s") + " couldn't be downloaded.";
    return res;
}
}
