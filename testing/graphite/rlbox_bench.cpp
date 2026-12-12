#define RLBOX_SINGLE_THREADED_INVOCATIONS
#define RLBOX_USE_STATIC_CALLS() rlbox_wasm2c_sandbox_lookup_symbol
#define RLBOX_WASM2C_MODULE_NAME graphite
#include "graphite.h"
#include "rlbox_wasm2c_sandbox.hpp"
#include "rlbox.hpp"
extern "C" {
#include "font.h"
int session_open(unsigned (*)(unsigned, unsigned, unsigned char *));
int session_shape(const uint16_t *, unsigned, unsigned char *, unsigned);
void session_close(void);
}
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

using backend = rlbox::rlbox_wasm2c_sandbox;
using sandbox_type = rlbox::rlbox_sandbox<backend>;
template<class T> using taint = rlbox::tainted<T,backend>;
static font_file font;
static unsigned callbacks, tables;
static taint<unsigned> table(sandbox_type &box, taint<unsigned> tag, taint<unsigned> off,
                             taint<unsigned char *> dest)
{
    uint32_t pos, len;
    ++callbacks;
    unsigned offset = off.copy_and_verify([](unsigned v){return v;});
    if (!offset) ++tables;
    if (!font_table(&font,tag.copy_and_verify([](unsigned v){return v;}),&pos,&len) || offset>=len)
        return 0;
    size_t n = std::min<unsigned>(len-offset, 32768);
    rlbox::memcpy(box,dest,font.bytes+pos+offset,n);
    return len;
}
#if !defined(GRAPHITE_EMBEDDED)
static std::vector<unsigned char> load(const char *path)
{
    std::ifstream f(path,std::ios::binary);
    if (!f) std::exit(2);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
#else
extern "C" const unsigned char font_bytes[], font_end[], paragraph[], paragraph_end[], expected[], expected_end[];
#endif
static uint64_t timer()
{
#ifdef GRAPHITE_TARGET_CYCLES
    uint64_t v;
    asm volatile("csrr %0, 0xcc0" : "=r"(v) :: "memory");
    return v;
#else
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}
int main(int argc,char **argv)
{
#ifdef GRAPHITE_EMBEDDED
    (void)argc; (void)argv;
    std::vector<unsigned char> f(font_bytes,font_end), text(paragraph,paragraph_end), oracle(expected,expected_end);
#else
    if (argc!=4) return 2;
    auto f=load(argv[1]), text=load(argv[2]), oracle=load(argv[3]);
    #endif
    if (text.empty() || text.size()%2 || oracle.empty() || oracle.size()%12 || oracle.size()>9120) return 2;
    font={f.data(), f.size()};
    sandbox_type box;
    auto t=timer();
    if (!box.create_sandbox()) return 3;
    auto callback=box.register_callback(table);
    auto input=box.malloc_in_sandbox<uint16_t>(text.size()/2);
    auto output=box.malloc_in_sandbox<unsigned char>(9120);
    if (!input || !output) return 3;
    auto created=timer()-t;
    t=timer();
    auto ok=sandbox_invoke(box,session_open,callback);
    auto opened=timer()-t;
    if (!ok.copy_and_verify([](int v){return v==1;})) return 4;
    std::printf("create,%llu\nopen,%llu,%u,%u\n",(unsigned long long)created,(unsigned long long)opened,callbacks,tables);
    for (unsigned i=0;i<21;++i) {
        callbacks=0;
        t=timer();
        rlbox::memcpy(box,input,text.data(),text.size());
        auto n=sandbox_invoke(box,session_shape,input,(unsigned)(text.size()/2),output,9120u);
        unsigned count=n.copy_and_verify([](int v){return v>0 && v<=760 ? (unsigned)v : 0u;});
        if (!count) return 5;
        auto bytes=output.copy_and_verify_range([](std::unique_ptr<unsigned char[]> p){return p;},count*12);
        auto elapsed=timer()-t;
        if (count*12!=oracle.size() || !bytes || std::memcmp(bytes.get(),oracle.data(),oracle.size())) return 6;
        std::printf("shape,%llu,%u,%u\n",(unsigned long long)elapsed,callbacks,count);
    }
    sandbox_invoke(box,session_close);
    box.free_in_sandbox(output); box.free_in_sandbox(input);
    callback.unregister();
    box.destroy_sandbox();
    std::puts("GRAPHITE_RLBOX_PASS");
}
