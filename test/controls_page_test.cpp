// The page an application serves for its controls: the pieces stay under a compiler's limit and the script is whole.
#include <pxs/ControlsPage.h>

#include <cstdio>

static int failures = 0;
static void check(bool ok, const char *what)
{
    if (ok) return;
    std::printf("FAIL controls_page: %s\n", what);
    ++failures;
}

int main()
{
    const QByteArray script = pxs::controls::page::script(), style = pxs::controls::page::style();
    check(script.contains("press(") && script.contains("fetch('/info')") && script.endsWith("})();\n"), "the page's script is whole");
    namespace page = pxs::controls::page;
    for (const auto size : {sizeof(page::kStyleA), sizeof(page::kStyleB), sizeof(page::kBody), sizeof(page::kScriptA), sizeof(page::kScriptB),
                            sizeof(page::kScriptB2), sizeof(page::kScriptC), sizeof(page::kScriptC2), sizeof(page::kScriptD),
                            sizeof(page::kScriptE), sizeof(page::kScriptF)})
        check(size < 16000, "each piece of the page is under 16 KB");
    check(style.size() > 1000, "the page has its style");
    if (!failures) std::printf("controls_page: OK\n");
    return failures;
}
