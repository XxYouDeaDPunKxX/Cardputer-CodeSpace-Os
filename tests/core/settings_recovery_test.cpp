#include "csos/access_settings.hpp"
#include "csos/device_settings.hpp"
#include "csos/wifi_settings.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> durable,staged;
    BlobResult readResult=BlobResult::Ok,writeResult=BlobResult::Ok,commitResult=BlobResult::Ok;
    unsigned writes=0,commits=0;
    bool uncertainCommit=false,badReadback=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=durable.size();if(readResult!=BlobResult::Ok)return readResult;
        if(!size)return BlobResult::Missing;
        if(size>capacity)return BlobResult::Corrupt;
        std::copy(durable.begin(),durable.end(),out);
        if(badReadback && commits)out[size-1]^=1;
        return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data,std::size_t size) override {
        ++writes;if(writeResult!=BlobResult::Ok)return writeResult;
        staged.assign(data,data+size);return BlobResult::Ok;
    }
    BlobResult commit() override {
        ++commits;if(uncertainCommit)durable=staged;
        if(commitResult!=BlobResult::Ok)return commitResult;
        durable=staged;return BlobResult::Ok;
    }
};
template<class Store,class Settings> void recovery(const Settings& candidate,const Settings& other,const Settings& invalid) {
    Memory seed;Store seedStore(seed);CHECK(seedStore.save(candidate)==BlobResult::Ok);
    const auto desired=seed.durable;
    Memory alternative;Store altStore(alternative);CHECK(altStore.save(other)==BlobResult::Ok);
    CHECK(alternative.durable!=desired);
    for(unsigned corruption=0;corruption<4;++corruption) {
        Memory m;m.durable=desired;
        if(corruption==0)m.durable[0]='X';
        if(corruption==1)m.durable[7]=0xff;
        if(corruption==2)m.durable.pop_back();
        if(corruption==3)m.durable.push_back(0);
        const auto damaged=m.durable;Store store(m);
        CHECK(store.save(candidate)==BlobResult::Corrupt && m.durable==damaged && !m.writes);
        CHECK(store.save(candidate,SettingsSavePolicy::ReplaceDamaged)==BlobResult::Ok && m.durable==desired && m.writes==1 && m.commits==1);
        CHECK(store.save(candidate,SettingsSavePolicy::ReplaceDamaged)==BlobResult::Ok && m.writes==1);
        CHECK(store.save(other,SettingsSavePolicy::ReplaceDamaged)==BlobResult::InvalidInput && m.durable==desired && m.writes==1);
    }
    for(auto error:{BlobResult::Missing,BlobResult::Io,BlobResult::Incompatible}) {
        Memory m;m.durable=desired;m.readResult=error;Store store(m);
        CHECK(store.save(candidate,SettingsSavePolicy::ReplaceDamaged)!=BlobResult::Ok && m.durable==desired && !m.writes);
    }
    Memory missing;Store fresh(missing);CHECK(fresh.save(candidate,SettingsSavePolicy::ReplaceDamaged)==BlobResult::InvalidInput && !missing.writes);
    Memory incompatible;incompatible.durable=desired;incompatible.durable[4]=255;Store newer(incompatible);
    CHECK(newer.save(candidate,SettingsSavePolicy::ReplaceDamaged)==BlobResult::Incompatible && !incompatible.writes);
    Memory valid;valid.durable=alternative.durable;Store raced(valid);
    CHECK(raced.save(candidate,SettingsSavePolicy::ReplaceDamaged)==BlobResult::InvalidInput && !valid.writes && valid.durable==alternative.durable);
    for(unsigned fault=0;fault<4;++fault) {
        Memory m;m.durable={1};Store store(m);
        CHECK(store.save(invalid,SettingsSavePolicy::ReplaceDamaged)==BlobResult::InvalidInput && !m.writes);
        if(fault==0)m.writeResult=BlobResult::WriteFailed;
        if(fault==1)m.commitResult=BlobResult::CommitFailed;
        if(fault==2)m.badReadback=true;
        if(fault==3){m.commitResult=BlobResult::CommitFailed;m.uncertainCommit=true;}
        const auto result=store.save(candidate,SettingsSavePolicy::ReplaceDamaged);
        CHECK(result==(fault==0?BlobResult::WriteFailed:fault==2?BlobResult::VerifyFailed:BlobResult::CommitFailed));
        if(fault==3) {
            m.commitResult=BlobResult::Ok;
            CHECK(store.save(candidate,SettingsSavePolicy::ReplaceDamaged)==BlobResult::Ok && m.writes==1 && m.commits==1 && m.durable==desired);
        }
    }
    // Native corruption may be a read classification without decodable bytes.
    Memory native;native.durable={1};native.readResult=BlobResult::Corrupt;Store nativeStore(native);
    // The persistent native failure cannot be declared recovered by a write.
    CHECK(nativeStore.save(candidate,SettingsSavePolicy::ReplaceDamaged)==BlobResult::VerifyFailed && native.writes==1);
    CHECK(alternative.durable!=desired && seed.durable==desired); // Independent archive ports were untouched.
}
int main(){
    DeviceSettings device{1,2,2,0},otherDevice{5,6,0,1},invalidDevice{0,2,2,0};
    recovery<DeviceSettingsStore>(device,otherDevice,invalidDevice);
    AccessSettings access,otherAccess,invalidAccess;std::strcpy(access.desktopPin,"new-code");std::strcpy(otherAccess.desktopPin,"other-code");
    std::memset(invalidAccess.desktopPin,'x',sizeof invalidAccess.desktopPin);
    recovery<AccessSettingsStore>(access,otherAccess,invalidAccess);
    WifiProfiles wifi,otherWifi,invalidWifi;WifiProfile profile;std::strcpy(profile.ssid,"new-network");std::strcpy(profile.password,"new-pass");CHECK(wifi.remember(profile));
    std::strcpy(profile.ssid,"other-network");CHECK(otherWifi.remember(profile));invalidWifi.count=9;
    recovery<WifiSettingsStore>(wifi,otherWifi,invalidWifi);
    std::puts("PASS all three real settings stores: corrupt-only replacement, safe default, version/I-O/valid-race protection, verified persistence and exact uncertain-write retry");
}
