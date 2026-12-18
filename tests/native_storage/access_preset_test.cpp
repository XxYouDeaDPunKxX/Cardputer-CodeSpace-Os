#include "csos/access_storage.hpp"
#include "nvs.h"
#include "sdkconfig.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %u: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static std::vector<std::uint8_t> durable,staged;
static unsigned handles=0,commits=0;
std::int64_t esp_timer_get_time(){return 1000000;}
const char* esp_err_to_name(esp_err_t){return "fixture error";}
esp_err_t nvs_flash_init(){return ESP_OK;}
esp_err_t nvs_open(const char* name,nvs_open_mode_t,nvs_handle_t* out){
    CHECK(std::strcmp(name,"csos2_access")==0);*out=++handles;return ESP_OK;
}
void nvs_close(nvs_handle_t){CHECK(handles);--handles;}
esp_err_t nvs_get_blob(nvs_handle_t,const char* key,void* bytes,std::size_t* size){
    CHECK(std::strcmp(key,"credentials")==0);
    if(durable.empty())return ESP_ERR_NVS_NOT_FOUND;
    if(bytes){CHECK(*size>=durable.size());std::memcpy(bytes,durable.data(),durable.size());}
    *size=durable.size();return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t,const char* key,const void* bytes,std::size_t size){
    CHECK(std::strcmp(key,"credentials")==0);
    const auto p=static_cast<const std::uint8_t*>(bytes);staged.assign(p,p+size);return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t){durable=staged;++commits;return ESP_OK;}
int main(){
    AccessSettings out;
#if CONFIG_CSOS_PRIVATE_ACCESS_PRESET
    CHECK(loadInitialAccessSettings(out)==BlobResult::Ok && commits==1 && durable.size()==604 && !handles);
    CHECK(std::strcmp(out.githubToken,"native-fixture-platform")==0);
    CHECK(loadInitialAccessSettings(out)==BlobResult::Ok && commits==1);
#else
    CHECK(loadInitialAccessSettings(out)==BlobResult::Missing && !commits && !handles && !out.githubToken[0]);
#endif
    AccessSettings manual;std::strcpy(manual.name,"manual-choice");
    CHECK(accessSettingsStorage().save(manual)==BlobResult::Ok);
    const auto before=commits;
    CHECK(loadInitialAccessSettings(out)==BlobResult::Ok && commits==before && !out.githubToken[0]);
    CHECK(std::strcmp(out.name,"manual-choice")==0);
    CHECK(accessSettingsStorage().save(AccessSettings{})==BlobResult::Ok);
    CHECK(loadInitialAccessSettings(out)==BlobResult::Ok && !out.name[0]);
    durable[4]=2;
    CHECK(loadInitialAccessSettings(out)==BlobResult::Incompatible && !out.githubToken[0] && !handles);
    durable[4]=1;durable[0]='X';
    CHECK(loadInitialAccessSettings(out)==BlobResult::Corrupt && !out.githubToken[0] && !handles);
    std::puts("PASS actual native access boot binding: optional verified first install, retained manual/empty records, protected damaged/versioned archive");
}
