#include "prx/libSceNKWebKit/tests/PageLoadFileScene.hpp"

#include <memory>

namespace {

using namespace PageLoadFileScene;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;

std::string EventNames(const std::string& events) {
    std::string names;
    for (std::size_t start = 1; start < events.size();) {
        const auto end = std::min(events.find('\n', start), events.size());
        names += (names.empty() ? "" : ", ") + events.substr(start, events.find(" |", start) - start);
        start = end + 1;
    }
    return names;
}

void TestDomains() {
    ServeFiles();
    const auto port = server->root.substr(16);
    server->Serve("away/a.png", {RedirectTo("http://two.localhost" + port + "a.png")});
    server->Serve("domains.html", {PageOf("<img src=a.png><img src=http://localhost" + port + "a.png><img src=http://sub.one.localhost" + port + "missing.png><img src=away/a.png><img src=data:image/png,x><img src=http://three.localhost:25/a.png>")});
    server->Serve("plain.html", {PageOf("<title>Plain</title>")});
    NetworkScene scene;
    RequireText(DomainsOf(scene), "domains");
    scene.RunURL("domains.html");
    const auto domains = DomainsOf(scene);
    for (const char* domain : {" localhost", " one.localhost", " two.localhost", " nullOrigin"}) RequirePart(domains, domain);
    Require(domains.find("127.0.0.1") == std::string::npos && (domains.find(" three.localhost") != std::string::npos) == (Program() < 0x05000000));
    WKPageClearLoadedSubresourceDomains(scene.page);
    RequireText(DomainsOf(scene), "domains");
    scene.RunURL("domains.html");
    scene.RunURL("plain.html");
    RequireText(DomainsOf(scene), "domains");
    server->Serve("named.html", {PageOf("<style>p { background: url(a.png) } q { background: url(http://four.localhost/a.png) }</style>")});
    scene.RunURL("named.html");
    std::string text;
    RequireText(Stopped([&] {
        WKPageLoadedSubresourceDomains(scene.page, &TakeDomains, &text);
        RunUntilIdle();
    }), "WKPageLoadedSubresourceDomains: a sheet that names a file of another domain not implemented");
    WKPageClose(scene.page);
    RequireText(DomainsOf(scene), "domains");
}

void TestHeadersOfFiles() {
    ServeFiles();
    const auto port = server->root.substr(16);
    server->Serve("dir/page.html?q", {PageOf("<img src=../a.png><img referrerpolicy=no-referrer src=../b.png><img src=http://localhost" + port + "c.png><img crossorigin src=http://localhost" + port
        + "d.png><link rel=stylesheet href=../a.css><img crossorigin src=../e.png><meta name=referrer content=origin><img src=../f.png>", "Content-Type: text/html\r\nSet-Cookie: page=1; Path=/\r\n")});
    server->TakeRequests();
    NetworkScene scene;
    scene.RunURL("dir/page.html?q#f");
    const auto requests = server->TakeRequests();
    const auto page = server->root + "dir/page.html?q", origin = server->root.substr(0, server->root.size() - 1);
    const bool knowsWebP = Program() >= 0x05000000, tellsMetadata = ProgramWebKitVersion() == WebKitVersion::V616;
    const std::string images = std::string(knowsWebP ? "image/webp," : "") + "image/png,image/svg+xml,image/*;q=0.8,*/*;q=0.5";
    RequireText(HeaderOf(requests, "a.png", "Accept"), images);
    RequireText(HeaderOf(requests, "a.css", "Accept"), "text/css,*/*;q=0.1");
    RequireText(HeaderOf(requests, "a.png", "Referer"), page);
    RequireText(HeaderOf(requests, "b.png", "Referer"), "none");
    RequireText(HeaderOf(requests, "c.png", "Referer"), page);
    RequireText(HeaderOf(requests, "f.png", "Referer"), server->root);
    RequireText(HeaderOf(requests, "a.png", "User-Agent"), HeaderOf(requests, "dir/page.html?q", "User-Agent"));
    RequireText(HeaderOf(requests, "a.png", "Cookie"), "page=1");
    Require(HeaderOf(requests, "c.png", "Cookie") != "page=1");
    RequireText(HeaderOf(requests, "e.png", "Cookie"), "page=1");
    RequireText(HeaderOf(requests, "a.png", "Origin"), "none");
    RequireText(HeaderOf(requests, "d.png", "Origin"), origin);
    RequireText(HeaderOf(requests, "e.png", "Origin"), origin);
    RequireText(HeaderOf(requests, "a.png", "Upgrade-Insecure-Requests"), "none");
    RequireText(HeaderOf(requests, "a.png", "Sec-Fetch-Dest"), tellsMetadata ? "image" : "none");
    RequireText(HeaderOf(requests, "a.css", "Sec-Fetch-Dest"), tellsMetadata ? "style" : "none");
    RequireText(HeaderOf(requests, "a.png", "Sec-Fetch-Mode"), tellsMetadata ? "no-cors" : "none");
    RequireText(HeaderOf(requests, "d.png", "Sec-Fetch-Mode"), tellsMetadata ? "cors" : "none");
    RequireText(HeaderOf(requests, "a.png", "Sec-Fetch-Site"), tellsMetadata ? "same-origin" : "none");
    RequireText(HeaderOf(requests, "c.png", "Sec-Fetch-Site"), tellsMetadata ? "cross-site" : "none");

    const auto other = "http://localhost" + port;
    server->Serve("cookie.png", {ImageOf("Set-Cookie: file=1; Path=/\r\n")});
    server->Serve("anonymous.png", {ImageOf("Access-Control-Allow-Origin: *\r\nSet-Cookie: anonymous=1; Path=/\r\n")});
    server->Serve("cookie.html", {PageOf("<img src=" + other + "cookie.png><img crossorigin src=" + other + "anonymous.png>")});
    server->Serve("back.png", {RedirectTo(server->root + "own.png", "Access-Control-Allow-Origin: *\r\n")});
    server->Serve("over.png", {RedirectTo(other + "there.png")});
    server->Serve("plain.png", {RedirectTo(other + "far.png")});
    server->Serve("stay.png", {RedirectTo(other + "kept.png", "Access-Control-Allow-Origin: *\r\n")});
    for (const char* name : {"own.png", "there.png", "far.png", "kept.png"}) server->Serve(name, {ImageOf("Access-Control-Allow-Origin: *\r\n")});
    server->Serve("after.html", {PageOf("<img src=" + other + "c.png><img crossorigin src=" + other + "d.png><img crossorigin src=" + other + "back.png><img crossorigin src=over.png><img src=plain.png><img crossorigin src=" + other + "stay.png>")});
    scene.RunURL("cookie.html");
    server->TakeRequests();
    scene.RunURL("after.html");
    const auto later = server->TakeRequests();
    for (const char* name : {"c.png", "d.png", "back.png", "there.png", "far.png", "kept.png"}) {
        for (const char* cookie : {"file=1", "anonymous=1"}) RequirePart(HeaderOf(later, name, "Cookie"), cookie);
    }
    RequireText(HeaderOf(later, "own.png", "Cookie"), "page=1");
    RequireText(HeaderOf(later, "own.png", "Origin"), "null");
    for (const char* header : {"Sec-Fetch-Dest", "Sec-Fetch-Mode", "Sec-Fetch-Site"}) {
        for (const char* name : {"own.png", "there.png"}) RequireText(HeaderOf(later, name, header), "none");
    }
    RequireText(HeaderOf(later, "far.png", "Sec-Fetch-Site"), tellsMetadata ? "cross-site" : "none");
    RequireText(HeaderOf(later, "kept.png", "Sec-Fetch-Mode"), tellsMetadata ? "cors" : "none");
}

void TestProgramsBefore500() {
    if (Program() != 0x05000000) return;
    ProgramSdk::Use(0x03000000);
    TestDomains();
    TestHeadersOfFiles();
    ProgramSdk::Use(0x05000000);
}

void TestOpenFiles() {
    ServeFiles();
    const auto runWith = [](const std::string& file, std::string_view body) {
        server->Serve(file, {Later(file.ends_with("css") ? SheetOf("@import 'b.css';") : ImageOf())});
        server->Serve("open.html", {PageOf(body)});
        server->TakeRequests();
        auto scene = std::make_unique<NetworkScene>();
        scene->LoadURL("open.html");
        scene->RunUntil({"\nparsed"});
        std::string seen;
        WaitUntil([&] { return (seen += " " + Sorted(server->TakeRequests())).find(file) != std::string::npos; }, __LINE__);
        return scene;
    };
    for (const auto& [file, body] : {std::pair{"late.png", "<img src=late.png>"}, {"late.css", "<link rel=stylesheet href=late.css>"}, {"late.css", "<style>@import 'late.css';</style>"}}) {
        const auto scene = runWith(file, body);
        Require(scene->events.find("\nfinish") == std::string::npos);
        Require(WKPageGetEstimatedProgress(scene->page) < 1);
        server->Release();
        scene->RunUntil({"\nfinish"});
        RequireText(EventNames(scene->Take()), "action, start, response shown, commit, parsed, finish");
        RequireText(Sorted(server->TakeRequests()), std::string_view(file) == "late.css" ? "b.css" : "");
    }
    const auto scene = runWith("late.png", "<link rel=preload as=image href=late.png>");
    scene->RunUntil({"\nfinish"});
    server->Release();
}

void TestFilesOfHeldText() {
    ServeFiles();
    const std::string files = "<title>Held</title><img src=a.png><style>@import 'b.css';</style><link rel=stylesheet href=c.css>";
    const std::string head = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nLink: <d.png>; rel=preload; as=image\r\nContent-Length: ";
    const auto requestsUntilNow = [] {
        NetworkScene other;
        RequirePart(other.RunURL("a.html"), "\nfinish");
        return Sorted(server->TakeRequests());
    };
    for (const bool isRefused : {true, false}) {
        const auto text = files + (isRefused ? "<embed src=x>" : "<p>x"), rest = std::string("<p>y");
        server->Serve("held.html", {{head + std::to_string(text.size() + rest.size()) + "\r\n\r\n" + text, false, rest}});
        server->TakeRequests();
        NetworkScene scene;
        scene.LoadURL("held.html");
        if (isRefused) {
            constexpr std::string_view stop = "NKWebKit page load: a document with the element embed not implemented";
            RequireText(NetworkScene::NextStop(), stop);
            Require(scene.events.find("\ncommit") == std::string::npos);
            RequireText(requestsUntilNow(), "a.html held.html");
            server->Release();
            for (const char* moment : {"rest", "end"}) RequireText(std::string(moment) + NetworkScene::NextStop(), moment + std::string(stop));
            RequireText(requestsUntilNow(), "a.html");
            continue;
        }
        scene.RunUntil({"\ncommit"});
        std::string seen;
        WaitUntil([&] { return (seen += " " + Sorted(server->TakeRequests())).find("d.png") != std::string::npos; }, __LINE__);
        for (const char* name : {"a.png", "b.css", "c.css"}) Require(seen.find(name) == std::string::npos);
        RequireText(requestsUntilNow(), "a.html");
        server->Release();
        scene.RunUntil({"\nfinish"});
        RequireText(requestsUntilNow(), "a.html a.png b.css c.css");
        RequireText(TitleOf(scene), "Held");
    }
}

void TestStop() {
    server->Serve("never.png", {Never()});
    server->Serve("never.html", {PageOf("<title>Never</title><img src=never.png>")});
    server->Serve("a.html", {PageOf("<title>A</title><p>a")});
    const auto open = [](NetworkScene& scene) {
        scene.LoadURL("never.html");
        scene.RunUntil({"\nparsed"});
        WaitUntil([] { return server->waitingAnswers == 1; }, __LINE__);
        scene.Take();
    };
    NetworkScene scene;
    scene.ListenToState();
    open(scene);
    WKPageStopLoading(scene.page);
    scene.RunUntil({"\nbroken"});
    RequirePart(scene.events, "\nbroken WebKitErrorDomain 302 'Load request cancelled' never.html | never.html - never.html - 1.00");
    RequirePart(scene.events, "\nloading");
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
    RequireText(TitleOf(scene), "Never");

    std::string images;
    for (int index = 0; index < 30; ++index) images += "<img src=never.png?" + std::to_string(index) + ">";
    for (int index = 0; index < 30; ++index) server->Serve("never.png?" + std::to_string(index), {Never()});
    server->Serve("images.html", {PageOf(images)});
    server->Serve("silent.html", {Never()});
    scene.LoadURL("images.html");
    WaitUntil([] { return server->waitingAnswers == 6; }, __LINE__);
    server->TakeRequests();
    scene.LoadURL("silent.html");
    std::vector<std::string> requests;
    WaitUntil([&] { return !(requests = server->TakeRequests()).empty(); }, __LINE__);
    RequireText(Sorted(requests), "silent.html");
    WaitUntil([] { return server->waitingAnswers == 1; }, __LINE__);
    Require(server->TakeRequests().empty());
    WKPageStopLoading(scene.page);
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
    scene.Take();

    open(scene);
    const auto events = scene.RunURL("a.html");
    Require(events.find("\nbroken") == std::string::npos && events.find("\nfail") == std::string::npos);
    RequirePart(events, "\nstart | a.html a.html never.html - 0.50");
    RequirePart(events, "\nfinish | a.html - a.html - 1.00");
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);

    server->Serve("cut.html", {{"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 5000\r\n\r\n<title>T</title><img src=late.png>" + std::string(1100, ' ')}});
    server->Serve("late.png", {Later(ImageOf())});
    server->TakeRequests();
    scene.Take();
    scene.LoadURL("cut.html");
    std::string seen;
    WaitUntil([&] { return (seen += " " + Sorted(server->TakeRequests())).find("late.png") != std::string::npos; }, __LINE__);
    RunUntilIdle();
    Require(scene.events.find("\nbroken") == std::string::npos);
    server->Release();
    scene.RunUntil({"\nbroken"});
    RequirePart(scene.events, "\nbroken CurlErrorDomain 18 'Transferred a partial file' cut.html | cut.html - cut.html - 1.00");
    Require(scene.events.find("\nparsed") == std::string::npos);
}

void TestLocalPageAfterAnOpenFile() {
    const Folder folder;
    folder.Write("next.html", "<title>Next</title>");
    server->Serve("never.png", {Never()});
    server->Serve("never.html", {PageOf("<title>Never</title><img src=never.png>")});
    NetworkScene scene;
    scene.LoadURL("never.html");
    scene.RunUntil({"\nparsed"});
    WaitUntil([] { return server->waitingAnswers == 1; }, __LINE__);
    scene.Take();
    scene.Load("file:///page/next.html");
    scene.RunUntil({"\nfinish"});
    RequirePart(scene.events, "\ncommit | file:///page/next.html - file:///page/next.html - 0.50");
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
}

void TestMergedStyles() {
    for (const std::string name : {"html", "body"}) {
        const auto start = "<!doctype html><meta charset=utf-8><title>T</title><body><p>x" + std::string(2000, ' ');
        const auto rest = "<" + name + " style='background: url(http://four.localhost/a.png)'>";
        server->Serve("merged.html", {{"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " + std::to_string(start.size() + rest.size()) + "\r\n\r\n" + start, false, rest}});
        NetworkScene scene;
        scene.LoadURL("merged.html");
        scene.RunUntil({"\ncommit"});
        RequireText(DomainsOf(scene), "domains");
        server->Release();
        scene.RunUntil({"\nfinish"});
        std::string text;
        RequireText(Stopped([&] {
            WKPageLoadedSubresourceDomains(scene.page, &TakeDomains, &text);
            RunUntilIdle();
        }), "WKPageLoadedSubresourceDomains: a sheet that names a file of another domain not implemented");
    }
}

void TestUnknownMedia() {
    NetworkScene scene;
    server->Serve("media.html", {PageOf("<picture><source media='(min-width: 1px)' srcset=a.png><img src=b.png></picture>")});
    RequireText(scene.StopReason("media.html"), "NKWebKit page load with a picture source for the media \"(min-width: 1px)\" not implemented");
}

void APS5_VABI TakeData(const void* data, const void*, void* context) {
    static_cast<std::string*>(context)->append(reinterpret_cast<const char*>(WKDataGetBytes(data)), WKDataGetSize(data));
}

std::string DataOf(const Scene& scene, const std::string& address) {
    std::string data;
    const Owned addressRef(WKURLCreateWithUTF8CString(NetworkScene::FullAddress(address).c_str()));
    WKFrameGetResourceData(WKPageGetMainFrame(scene.page), addressRef.Get(), &TakeData, &data);
    RunUntilIdle();
    return data;
}

Reply FileOf(std::string_view type, std::string_view body, const std::string& headers = "") { return PageOf(body, "Content-Type: " + std::string(type) + "\r\n" + headers); }

void TestDataOfFiles() {
    const std::string gif = "GIF89a and the rest", png = "\x89PNG\r\n\x1a\n and the rest", vector = "<svg xmlns='http://www.w3.org/2000/svg'/>";
    server->Serve("a.gif", {FileOf("image/gif", gif)});
    server->Serve("a.png", {FileOf("text/plain", png)});
    server->Serve("a.svg", {FileOf("image/svg+xml", vector)});
    server->Serve("bad.png", {FileOf("image/png", "a text that is not a picture")});
    server->Serve("short.gif", {FileOf("image/gif", "GIF89a")});
    server->Serve("missing.gif", {PageOf(gif, "Content-Type: image/gif\r\n", "404 Not Found")});
    server->Serve("moved.gif", {RedirectTo("/target.gif")});
    server->Serve("target.gif", {FileOf("image/gif", gif)});
    server->Serve("b.css", {SheetOf("@import 'c.css';")});
    server->Serve("c.css", {SheetOf("i{}")});
    server->Serve("nosniff.css", {FileOf("text/plain", "n{}", "X-Content-Type-Options: nosniff\r\n")});
    server->Serve("missing.css", {PageOf("m{}", "Content-Type: text/css\r\n", "404 Not Found")});
    server->Serve("cut.css", {Reply{"HTTP/1.1 200 OK\r\nContent-Type: text/css\r\nContent-Length: 900000\r\n\r\n" + std::string(600000, ' ')}});
    server->Serve("cut.js", {Reply{"HTTP/1.1 200 OK\r\nContent-Type: text/javascript\r\nContent-Length: 900000\r\n\r\n" + std::string(600000, ' ')}});
    server->Serve("a.js", {FileOf("text/javascript", "a()")});
    server->Serve("far.css", {SheetOf("f{}")});
    server->Serve("shared.css", {SheetOf("s{}", "Access-Control-Allow-Origin: *\r\n")});
    server->Serve("refused.css", {SheetOf("r{}")});
    const auto elsewhere = AddressOnLocalhost("far.css"), shared = AddressOnLocalhost("shared.css"), refused = AddressOnLocalhost("refused.css");
    std::string body(kDeclared);
    for (const char* name : {"a.gif", "a.png", "a.svg", "bad.png", "short.gif", "missing.gif", "moved.gif"}) body += std::string("<img src=") + name + ">";
    for (const std::string& name : {std::string("b.css#x"), std::string("nosniff.css"), std::string("missing.css"), std::string("cut.css"), elsewhere}) body += "<link rel=stylesheet href='" + name + "'>";
    for (const std::string& name : {shared, refused}) body += "<link rel=stylesheet crossorigin href='" + name + "'>";
    server->Serve("data.html", {PageOf(body + "<link rel=preload as=script href=a.js><link rel=preload as=script href=cut.js>")});
    NetworkScene scene;
    RequirePart(scene.RunURL("data.html"), "\nfinish");
    WaitUntil([] { return OpenConnections() == 0; }, __LINE__);
    const std::pair<std::string, std::string> rows[] = {
        {"a.gif", gif}, {"a.gif#x", ""}, {"a.png", png}, {"a.svg", vector}, {"bad.png", ""}, {"short.gif", ""}, {"missing.gif", gif}, {"moved.gif", gif}, {"target.gif", ""}, {"other.gif", ""}, {"data.html", ""},
        {"b.css", "@import 'c.css';"}, {"b.css#x", ""}, {"c.css", "i{}"}, {"nosniff.css", "n{}"}, {"missing.css", ""}, {"cut.css", ""}, {"a.js", "a()"}, {"cut.js", ""}, {elsewhere, "f{}"}, {shared, "s{}"}, {refused, ""},
    };
    for (const auto& [address, data] : rows) RequireText(address + ": " + DataOf(scene, address), address + ": " + data);
    server->Serve("header.html", {PageOf("<link rel=stylesheet href=far.css>", "Content-Type: text/html\r\nLink: </a.js>;rel=preload;as=script, </far.css>;rel=preload;as=style\r\n")});
    RequirePart(scene.RunURL("header.html"), "\nfinish");
    WaitUntil([] { return OpenConnections() == 0; }, __LINE__);
    RequireText(DataOf(scene, "a.gif") + "|" + DataOf(scene, "a.js") + "|" + DataOf(scene, "far.css"), Program() < ProgramSdk::Sdk800 ? "||f{}" : "|a()|f{}");
}

void TestDataOfOpenFiles() {
    const auto sheet = SheetOf(std::string(200, ' ') + "p{}").text;
    server->Serve("open.css", {Later(Reply{sheet}), Reply{sheet.substr(0, sheet.size() - 4), true}});
    server->Serve("open.html", {PageOf(std::string(kDeclared) + "<p>x<link rel=stylesheet href=open.css>")});
    NetworkScene scene;
    for (const bool isStopped : {false, true}) {
        server->TakeRequests();
        scene.LoadURL("open.html");
        scene.RunUntil({"\nparsed"});
        WaitForRequests(2);
        RequireText(DataOf(scene, "open.css"), "");
        if (isStopped) WKPageStopLoading(scene.page);
        else server->Release();
        scene.Wait();
        RequireText(DataOf(scene, "open.css"), isStopped ? "" : std::string(200, ' ') + "p{}");
    }
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
}

void TestLocalFiles() {
    const Folder folder;
    server->Serve("b.css", {SheetOf("")});
    folder.Write("local.html", "<title>Local</title><link rel=stylesheet href=in/local.css><img src=a.png><img src=missing.png>");
    folder.Write("in/local.css", "@import '" + server->root + "b.css'; @import 'next.css'; @import 'missing.css';");
    folder.Write("in/next.css", "@import url(" + server->root + "b.css?next);");
    server->Serve("b.css?next", {SheetOf("")});
    server->TakeRequests();
    NetworkScene scene;
    scene.Load("file:///page/local.html");
    scene.RunUntil({"\nfinish"});
    const auto requests = server->TakeRequests();
    RequireText(Sorted(requests), "b.css b.css?next");
    for (const auto& request : requests) RequireText(HeaderOf({request}, PathOf(request), "Referer"), "none");
    RequireText(TitleOf(scene), "Local");
}

void TestImagesOff() {
    ServeFiles();
    server->Serve("off.html", {PageOf("<title>Off</title><img src=a.png><img src=http://one.localhost:1/a.png><link rel=stylesheet href=b.css><noscript><img src=c.png></noscript>")});
    NetworkScene scene;
    const auto* preferences = WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page));
    const auto requests = [&] {
        server->TakeRequests();
        RequirePart(scene.RunURL("off.html"), "\nfinish");
        return Sorted(server->TakeRequests());
    };
    WKPreferencesSetLoadsImagesAutomatically(preferences, false);
    RequireText(requests(), "b.css off.html");
    WKPreferencesSetLoadsImagesAutomatically(preferences, true);
    RequireText(requests(), "a.png b.css off.html");
    WKPreferencesSetJavaScriptEnabled(preferences, false);
    RequireText(requests(), "a.png b.css c.png off.html");
}

}  // namespace

int main() {
    RunFileTests({&TestDomains, &TestHeadersOfFiles, &TestProgramsBefore500, &TestOpenFiles, &TestFilesOfHeldText, &TestStop, &TestLocalPageAfterAnOpenFile, &TestMergedStyles, &TestUnknownMedia, &TestDataOfFiles, &TestDataOfOpenFiles, &TestLocalFiles, &TestImagesOff});
}
