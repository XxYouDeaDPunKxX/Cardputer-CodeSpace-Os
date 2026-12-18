#include "csos/device_settings.hpp"
#include "csos/detail/verified_blob_save.hpp"
#include <array>
namespace csos {
const char* deviceQualityName(std::uint8_t value) {
    static constexpr const char* names[]{"Fast","Normal","Sharp"};
    return value<3?names[value]:"Unknown";
}
const char* deviceFpsName(std::uint8_t value) {
    static constexpr const char* names[]{"Max","30","20","15","Server"};
    return value<5?names[value]:"Unknown";
}
bool DeviceSettings::valid() const {
    return hudBrightness>=1 && hudBrightness<=10 && tftBrightness>=1 && tftBrightness<=10 && quality<=2 && fpsCap<=4
        && volume<=10 && micDb<=20 && outputDb<=20;
}
namespace {
using Record=std::array<std::uint8_t,16>;
DeviceSettings decode(const Record& bytes) {
    DeviceSettings value{bytes[8],bytes[9],bytes[10],bytes[11]};
    if(bytes[4]==2){value.volume=bytes[12];value.micDb=bytes[13];value.outputDb=bytes[14];}
    return value;
}
BlobResult validate(const Record& bytes) {
    if(bytes[0]!='C' || bytes[1]!='S' || bytes[2]!='D' || bytes[3]!='2')return BlobResult::Corrupt;
    if(bytes[4]!=1 && bytes[4]!=2)return BlobResult::Incompatible;
    if(bytes[5] || bytes[6] || bytes[7] || bytes[15] || !decode(bytes).valid())return BlobResult::Corrupt;
    return BlobResult::Ok;
}
BlobResult read(BlobPort& port,Record& bytes) {
    bytes={};std::size_t size=0;const auto result=port.read(bytes.data(),bytes.size(),size);
    if(result!=BlobResult::Ok)return result;
    if(size==12 && bytes[4]!=2)return BlobResult::Ok;
    if(size==bytes.size() && bytes[4]!=1)return BlobResult::Ok;
    return BlobResult::Corrupt;
}
}
BlobResult DeviceSettingsStore::load(DeviceSettings& out) {
    out={};Record bytes{};const auto result=read(port_,bytes);
    if(result!=BlobResult::Ok)return result;
    const auto format=validate(bytes);if(format!=BlobResult::Ok)return format;
    out=decode(bytes);return BlobResult::Ok;
}
BlobResult DeviceSettingsStore::save(const DeviceSettings& value,SettingsSavePolicy policy) {
    if(!value.valid())return BlobResult::InvalidInput;
    const Record desired{'C','S','D','2',2,0,0,0,value.hudBrightness,value.tftBrightness,value.quality,value.fpsCap,
        value.volume,value.micDb,value.outputDb,0};
    Record previous{};
    return detail::saveVerifiedBlob(port_, desired, previous, policy, read, validate);
}
} // namespace csos
