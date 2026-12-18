#include "csos/access_settings.hpp"
#include "csos/detail/verified_blob_save.hpp"
#include <array>
#include <cstring>
#include <cstdio>
#include <memory>
#include <new>
namespace csos {
bool codespaceMatchesHost(const char* name,const char* host) {
    if(!name || !host || !name[0]) return false;
    unsigned length=0; while(length<81 && name[length]) ++length;
    if(length==81) return false;
    char expected[128]{}; const auto written=std::snprintf(expected,sizeof expected,"%s-8089.app.github.dev",name);
    if(written<=0 || static_cast<unsigned>(written)>=sizeof expected) return false;
    const auto lower=[](char c) { return c>='A' && c<='Z'?static_cast<char>(c-'A'+'a'):c; };
    for(unsigned i=0;i<sizeof expected;++i) {
        if(lower(expected[i])!=lower(host[i])) return false;
        if(!expected[i]) return true;
    }
    return false;
}
namespace {
using Record=std::array<std::uint8_t,604>;
struct SaveScratch { Record desired,previous; };
constexpr unsigned offsets[]{8,89,345,410,539},sizes[]{81,256,65,129,65};
static_assert(sizeof(AccessSettings::name)==81 && sizeof(AccessSettings::githubToken)==256
    && sizeof(AccessSettings::serviceUser)==65 && sizeof(AccessSettings::servicePassword)==129
    && sizeof(AccessSettings::desktopPin)==65,"Update the versioned access record when field capacities change");
template<std::size_t N> bool validField(const char (&value)[N]) {
    for(unsigned i=0;i<N;++i) {
        if(!value[i]) return true;
        const auto byte=static_cast<unsigned char>(value[i]);
        if(byte<32 || byte>126) return false;
    }
    return false;
}
BlobResult validate(const Record& bytes) {
    if(bytes[0]!='C' || bytes[1]!='S' || bytes[2]!='A' || bytes[3]!='2') return BlobResult::Corrupt;
    if(bytes[4]!=1) return BlobResult::Incompatible;
    if(bytes[5] || bytes[6] || bytes[7]) return BlobResult::Corrupt;
    for(unsigned field=0;field<5;++field) {
        bool ended=false;
        for(unsigned i=0;i<sizes[field];++i) {
            const auto byte=bytes[offsets[field]+i];
            if(!byte) ended=true;
            else if(ended || byte<32 || byte>126) return BlobResult::Corrupt;
        }
        if(!ended) return BlobResult::Corrupt;
    }
    return BlobResult::Ok;
}
Record encode(const AccessSettings& settings) {
    Record record{'C','S','A','2',1,0,0,0};
    const char* fields[]{settings.name,settings.githubToken,settings.serviceUser,settings.servicePassword,settings.desktopPin};
    for(unsigned i=0;i<5;++i) std::memcpy(record.data()+offsets[i],fields[i],std::strlen(fields[i]));
    return record;
}
BlobResult readRecord(BlobPort& port,Record& record) {
    std::size_t size=0; const auto result=port.read(record.data(),record.size(),size);
    if(result!=BlobResult::Ok) return result;
    return size==record.size()?BlobResult::Ok:BlobResult::Corrupt;
}
}
bool AccessSettings::valid() const {
    return validField(name) && validField(githubToken) && validField(serviceUser)
        && validField(servicePassword) && validField(desktopPin);
}
bool AccessSettings::hasGithubCredentials() const { return valid() && name[0] && githubToken[0]; }
bool AccessSettings::hasServiceCredentials() const { return valid() && serviceUser[0] && servicePassword[0]; }
bool AccessSettings::hasDesktopCredentials() const { return valid() && desktopPin[0]; }
BlobResult AccessSettingsStore::load(AccessSettings& out) {
    out={}; Record record{}; const auto result=readRecord(port_,record);
    if(result!=BlobResult::Ok) return result;
    const auto format=validate(record); if(format!=BlobResult::Ok) return format;
    char* fields[]{out.name,out.githubToken,out.serviceUser,out.servicePassword,out.desktopPin};
    for(unsigned i=0;i<5;++i) std::memcpy(fields[i],record.data()+offsets[i],sizes[i]);
    return BlobResult::Ok;
}
BlobResult AccessSettingsStore::save(const AccessSettings& settings,SettingsSavePolicy policy) {
    if(!settings.valid()) return BlobResult::InvalidInput;
    const auto scratch=std::unique_ptr<SaveScratch>(new(std::nothrow) SaveScratch{encode(settings),{}});
    if(!scratch)return BlobResult::NoMemory;
    const auto& desired=scratch->desired;auto& previous=scratch->previous;
    return detail::saveVerifiedBlob(port_, desired, previous, policy, readRecord, validate);
}
BlobResult AccessSettingsStore::loadInitial(AccessSettings& out,const AccessSettings& preset,const char* configuredHost) {
    const auto loaded=load(out);
    if(loaded!=BlobResult::Missing)return loaded;
    if(!preset.hasGithubCredentials() || !preset.hasServiceCredentials() || !preset.hasDesktopCredentials()
        || !codespaceMatchesHost(preset.name,configuredHost))return BlobResult::InvalidInput;
    const auto saved=save(preset);
    return saved==BlobResult::Ok?load(out):saved;
}
} // namespace csos
