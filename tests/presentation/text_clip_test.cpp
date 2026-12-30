// Include the real private helper without adding a production test interface.
#include "../../firmware/components/csos_ui/local_renderer.cpp"
#include <cstdlib>

#define CHECK(expression) do { if(!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)

struct CountedFont : lgfx::IFont {
    mutable unsigned glyphs=0;
    font_type_t getType() const override { return fonts::Font4.getType(); }
    void getDefaultMetric(lgfx::FontMetrics* m) const override { fonts::Font4.getDefaultMetric(m); }
    bool updateFontMetric(lgfx::FontMetrics* m,std::uint16_t c) const override { return fonts::Font4.updateFontMetric(m,c); }
    std::size_t drawChar(lgfx::LGFXBase* g,std::int32_t x,std::int32_t y,std::uint16_t c,
                         const lgfx::TextStyle* s,lgfx::FontMetrics* m,std::int32_t& filled) const override {
        ++glyphs;
        return fonts::Font4.drawChar(g,x,y,c,s,m,filled);
    }
};

int main() {
    CountedFont counted;
    M5Canvas actual,reference;
    for(auto* canvas:{&actual,&reference}) {
        canvas->setPsram(false);canvas->setColorDepth(16);
        CHECK(canvas->createSprite(320,16));
        canvas->setFont(&counted);canvas->setTextWrap(false,false);
    }
    // Both positions used to enter Font4 even though no output pixel could change.
    csos::text(actual,5,-100,"Invisible",.78f);
    CHECK(counted.glyphs==0);
    csos::text(actual,5,16,"Invisible",.78f);
    CHECK(counted.glyphs==0);
    csos::text(actual,5,-100,nullptr,.78f); // M5GFX print(nullptr) is a no-op.
    CHECK(counted.glyphs==0);

    unsigned cases=0;
    for(float size:{.46f,.50f,.55f,.58f,.59f,.60f,.62f,.65f,.66f,.67f,.68f,.70f,
                    .71f,.72f,.75f,.78f,.80f,.85f,.88f,.90f,1.02f,1.30f})
        for(int y=-52;y<=24;++y)
            for(const char* value:{"Aa 01%gj", "A\nB\nC", "Caf\xc3\xa9", "A\rB"}) {
                actual.fillScreen(0x1234);reference.fillScreen(0x1234);
                csos::text(actual,5,y,value,size,0xF234,0x1234);
                reference.setTextSize(size);reference.setTextColor(0xF234,0x1234);
                reference.setCursor(5,y);reference.print(value);
                CHECK(std::memcmp(actual.getBuffer(),reference.getBuffer(),320*16*2)==0);
                CHECK(actual.textWidth("Next label")==reference.textWidth("Next label"));
                ++cases;
            }
    std::printf("Font4 visibility: %u exact pixel/metric cases; invisible lines decode zero glyphs.\n",cases);
}
