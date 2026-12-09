#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ChartScript.h"
#include "ZipExporter.h"
#include <cstdio>
#include <string>

void test(const char* line){
    auto r = bw::script::tokenize(line);
    std::printf("%-28s -> ", line);
    if(!r.ok){ std::printf("ERR %s\n", r.error.c_str()); return; }
    for(auto& t: r.tokens){
        const char* k = "?";
        switch(t.kind){
            case bw::script::TokKind::Bare:   k="Bare"; break;
            case bw::script::TokKind::Number: k="Num"; break;
            case bw::script::TokKind::Slash:  k="Slash"; break;
            case bw::script::TokKind::Colon:  k="Colon"; break;
            default: k="Other"; break;
        }
        std::printf("[%s:'%s'] ", k, t.text.c_str());
    }
    std::printf("\n");
}
int main(){
    SetConsoleOutputCP(CP_UTF8);
    std::printf("=== tokenizer 切分验证 ===\n");
    test("export 1234.zip");
    test("export 3456.zip");
    test("export eee");
    test("export out.zip /cover:cover.png");
    test("build /d:P7 /seed:1234");
    test("effect 12.5 speed");
    test("export 1.5.zip");
    test("build /d:1");
    test("export C:\\Music\\a b.zip");
    test("export \"C:\\My Music\\x.zip\"");
    return 0;
}
