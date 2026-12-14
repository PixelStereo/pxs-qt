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
    check(sizeof(pxs::controls::page::kScriptA) < 16000 && sizeof(pxs::controls::page::kScriptB) < 16000 &&
              sizeof(pxs::controls::page::kScriptC) < 16000 && sizeof(pxs::controls::page::kScriptD) < 16000 && style.size() > 1000,
          "each piece of the page is under 16 KB");
    if (!failures) std::printf("controls_page: OK\n");
    return failures;
}
