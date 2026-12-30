#include "csos/access_settings.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> durable,staged;
    BlobResult readResult=BlobResult::Ok,writeResult=BlobResult::Ok,commitResult=BlobResult::Ok;
    unsigned writes=0,commits=0; bool badReadback=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=durable.size(); if(readResult!=BlobResult::Ok) return readResult;
        if(!size) return BlobResult::Missing;
        if(size>capacity) return BlobResult::Corrupt;
        std::copy(durable.begin(),durable.end(),out);
        if(badReadback && commits) out[size-1]^=1;
        return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* bytes,std::size_t size) override {
        ++writes; if(writeResult!=BlobResult::Ok) return writeResult;
        staged.assign(bytes,bytes+size); return BlobResult::Ok;
    }
    BlobResult commit() override {
        ++commits; if(commitResult!=BlobResult::Ok) return commitResult;
        durable=staged; return BlobResult::Ok;
    }
};
static AccessSettings example() {
    AccessSettings value; std::strcpy(value.name,"sample-codespace"); std::strcpy(value.githubToken,"sample-token");
    std::strcpy(value.serviceUser,"sample-user"); std::strcpy(value.servicePassword,"sample-password");
    std::strcpy(value.desktopPin,"sample-pin"); return value;
}
static void missing_or_empty_is_fresh_unconfigured_and_never_writes() {
    Memory memory; AccessSettingsStore store(memory); auto out=example();
    CHECK(store.load(out)==BlobResult::Missing && !out.name[0] && !out.githubToken[0] && !out.desktopPin[0]);
    CHECK(out.valid() && !out.hasGithubCredentials() && !out.hasServiceCredentials() && !out.hasDesktopCredentials());
    CHECK(memory.writes==0 && memory.commits==0);
    CHECK(store.save(out)==BlobResult::Ok); CHECK(store.load(out)==BlobResult::Ok && out.valid());
}
static void credential_roles_are_independent_field_facts_not_endpoint_readiness() {
    AccessSettings value; std::strcpy(value.name,"sample"); CHECK(!value.hasGithubCredentials());
    std::strcpy(value.githubToken,"sample-token"); CHECK(value.hasGithubCredentials() && !value.hasServiceCredentials());
    std::strcpy(value.serviceUser,"sample-user"); CHECK(!value.hasServiceCredentials());
    std::strcpy(value.servicePassword,"sample-pass"); CHECK(value.hasServiceCredentials() && !value.hasDesktopCredentials());
    std::strcpy(value.desktopPin,"sample-pin"); CHECK(value.hasDesktopCredentials());
}
static void record_is_explicit_canonical_and_roundtrips_source_boundaries() {
    Memory memory; AccessSettingsStore store(memory); auto value=example();
    CHECK(store.save(value)==BlobResult::Ok && memory.durable.size()==604);
    const std::uint8_t header[]{'C','S','A','2',1,0,0,0};
    CHECK(std::equal(std::begin(header),std::end(header),memory.durable.begin()));
    CHECK(std::strcmp(reinterpret_cast<const char*>(memory.durable.data()+8),"sample-codespace")==0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(memory.durable.data()+89),"sample-token")==0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(memory.durable.data()+345),"sample-user")==0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(memory.durable.data()+410),"sample-password")==0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(memory.durable.data()+539),"sample-pin")==0);
    std::fill(std::begin(value.name),std::end(value.name)-1,'n');
    std::fill(std::begin(value.githubToken),std::end(value.githubToken)-1,'t');
    std::fill(std::begin(value.serviceUser),std::end(value.serviceUser)-1,'u');
    std::fill(std::begin(value.servicePassword),std::end(value.servicePassword)-1,'p');
    std::fill(std::begin(value.desktopPin),std::end(value.desktopPin)-1,'c');
    CHECK(value.valid() && store.save(value)==BlobResult::Ok); AccessSettings loaded;
    CHECK(store.load(loaded)==BlobResult::Ok && std::strlen(loaded.name)==80 && std::strlen(loaded.githubToken)==255);
    CHECK(std::strlen(loaded.serviceUser)==64 && std::strlen(loaded.servicePassword)==128 && std::strlen(loaded.desktopPin)==64);
}
static void invalid_inputs_are_refused_before_storage_and_dirty_tails_normalized() {
    Memory memory; AccessSettingsStore store(memory); auto value=example();
    std::memset(value.desktopPin,'x',sizeof value.desktopPin); CHECK(!value.valid());
    CHECK(store.save(value)==BlobResult::InvalidInput && memory.writes==0);
    value=example(); value.githubToken[3]='\n'; CHECK(!value.valid() && store.save(value)==BlobResult::InvalidInput);
    value=example(); value.name[0]=static_cast<char>(0xff); CHECK(!value.valid());
    value=example(); value.serviceUser[63]='x'; // bytes after the valid terminator are not serialized
    CHECK(store.save(value)==BlobResult::Ok && memory.durable[345+63]==0 && value.serviceUser[63]=='x');
    const auto count=memory.writes; CHECK(store.save(example())==BlobResult::Ok && memory.writes==count);
}
static void corrupt_or_incompatible_records_are_not_overwritten_or_returned_as_defaults() {
    Memory baseline; AccessSettingsStore seed(baseline); CHECK(seed.save(example())==BlobResult::Ok);
    for(unsigned kind=0;kind<6;++kind) {
        Memory memory; memory.durable=baseline.durable; BlobResult expected=BlobResult::Corrupt;
        if(kind==0) memory.durable[0]='X';
        if(kind==1) { memory.durable[4]=2; expected=BlobResult::Incompatible; }
        if(kind==2) memory.durable[7]=1;
        if(kind==3) memory.durable.pop_back();
        if(kind==4) memory.durable[8+80]='x'; // nonzero tail after name terminator
        if(kind==5) memory.durable[89+2]=1;
        AccessSettingsStore store(memory); auto out=example(); CHECK(store.load(out)==expected);
        CHECK(!out.name[0] && !out.servicePassword[0]);
        CHECK(store.save(example())==expected && memory.writes==0 && memory.commits==0);
    }
}
static void io_write_commit_and_readback_failures_keep_distinct_results() {
    for(unsigned kind=0;kind<4;++kind) {
        Memory memory; AccessSettingsStore store(memory); BlobResult expected=BlobResult::Io;
        if(kind==0) memory.readResult=BlobResult::Io;
        if(kind==1) { memory.writeResult=BlobResult::WriteFailed; expected=BlobResult::WriteFailed; }
        if(kind==2) { memory.commitResult=BlobResult::CommitFailed; expected=BlobResult::CommitFailed; }
        if(kind==3) { memory.badReadback=true; expected=BlobResult::VerifyFailed; }
        const auto value=example(); CHECK(store.save(value)==expected);
        CHECK(std::strcmp(value.githubToken,"sample-token")==0);
        if(kind==0) CHECK(memory.writes==0);
        if(kind==1) CHECK(memory.commits==0);
    }
}
static void first_install_preset_is_verified_and_existing_manual_records_win() {
    Memory memory; AccessSettingsStore store(memory); auto preset=example(); AccessSettings out;
    const auto host="sample-codespace-8089.app.github.dev";
    CHECK(store.loadInitial(out,preset,host)==BlobResult::Ok);
    CHECK(memory.writes==1 && memory.commits==1 && std::strcmp(out.githubToken,preset.githubToken)==0);
    std::strcpy(preset.githubToken,"changed-preset");
    CHECK(store.loadInitial(out,preset,host)==BlobResult::Ok && memory.writes==1);
    CHECK(std::strcmp(out.githubToken,"sample-token")==0);
    AccessSettings manual; std::strcpy(manual.name,"manual-choice");
    CHECK(store.save(manual)==BlobResult::Ok);
    const auto writes=memory.writes;
    CHECK(store.loadInitial(out,preset,host)==BlobResult::Ok && memory.writes==writes);
    CHECK(std::strcmp(out.name,"manual-choice")==0 && !out.githubToken[0]);
    CHECK(store.save(AccessSettings{})==BlobResult::Ok);
    CHECK(store.loadInitial(out,preset,host)==BlobResult::Ok && !out.name[0]);
}
static void initial_preset_cannot_bypass_invalid_record_or_failed_persistence() {
    const auto preset=example(); const auto host="sample-codespace-8089.app.github.dev";
    for(unsigned kind=0;kind<9;++kind) {
        Memory memory; AccessSettingsStore store(memory); auto out=example(); auto candidate=preset;
        BlobResult expected=BlobResult::InvalidInput;
        if(kind==0)candidate.githubToken[0]=0;
        if(kind==1)candidate.desktopPin[1]='\n';
        if(kind==2)std::strcpy(candidate.name,"different-target");
        if(kind==3){memory.durable={1};expected=BlobResult::Corrupt;}
        if(kind==4){CHECK(store.save(preset)==BlobResult::Ok);memory.durable[4]=2;memory.writes=0;expected=BlobResult::Incompatible;}
        if(kind==5){memory.readResult=BlobResult::Io;expected=BlobResult::Io;}
        if(kind==6){memory.writeResult=BlobResult::WriteFailed;expected=BlobResult::WriteFailed;}
        if(kind==7){memory.commitResult=BlobResult::CommitFailed;expected=BlobResult::CommitFailed;}
        if(kind==8){memory.badReadback=true;expected=BlobResult::VerifyFailed;}
        CHECK(store.loadInitial(out,candidate,host)==expected);
        CHECK(!out.githubToken[0] && !out.servicePassword[0] && !out.desktopPin[0]);
        if(kind<6)CHECK(memory.writes==0);
    }
}
int main() {
    missing_or_empty_is_fresh_unconfigured_and_never_writes();
    credential_roles_are_independent_field_facts_not_endpoint_readiness();
    record_is_explicit_canonical_and_roundtrips_source_boundaries();
    invalid_inputs_are_refused_before_storage_and_dirty_tails_normalized();
    corrupt_or_incompatible_records_are_not_overwritten_or_returned_as_defaults();
    io_write_commit_and_readback_failures_keep_distinct_results();
    first_install_preset_is_verified_and_existing_manual_records_win();
    initial_preset_cannot_bypass_invalid_record_or_failed_persistence();
    std::puts("Access settings: 8 source-role/format/persistence/preset scenarios passed.");
}
