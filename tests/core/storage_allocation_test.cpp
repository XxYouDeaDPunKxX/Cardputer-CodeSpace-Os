#include "csos/access_settings.hpp"
#include "csos/wifi_settings.hpp"
#include <cstdio>
#include <cstdlib>
#include <new>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
static bool refuseScratch;
// Test-only allocation failure; standard container allocations are unchanged.
void* operator new(std::size_t count,const std::nothrow_t&) noexcept {
    if(refuseScratch)return nullptr;
    try {return ::operator new(count);}catch(...){return nullptr;}
}
using namespace csos;
struct Untouched final : BlobPort {
    unsigned calls=0;
    BlobResult read(std::uint8_t*,std::size_t,std::size_t&) override {++calls;return BlobResult::Missing;}
    BlobResult write(const std::uint8_t*,std::size_t) override {++calls;return BlobResult::Ok;}
    BlobResult commit() override {++calls;return BlobResult::Ok;}
};
int main() {
    Untouched wifi,access;WifiSettingsStore profiles(wifi);AccessSettingsStore credentials(access);
    refuseScratch=true;
    CHECK(profiles.save({})==BlobResult::NoMemory && !wifi.calls);
    CHECK(credentials.save({})==BlobResult::NoMemory && !access.calls);
    refuseScratch=false;
    std::puts("PASS configuration scratch allocation refusal reports NoMemory before storage I/O");
}
