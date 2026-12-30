#include "csos/local_renderer.hpp"
#include <M5GFX.h>
#include <cstring>
#include <new>
#include <cstdio>
#include <algorithm>
#include <cmath>

namespace csos {
namespace {
constexpr std::uint16_t from332(unsigned c) {
    const auto r = (c >> 5) & 7, g = (c >> 2) & 7, b = c & 3;
    return ((r * 4 + (r >> 1)) << 11) | ((g * 9) << 5) | (b * 10 + (b >> 1));
}
constexpr std::uint16_t Background = from332(0), Ink = from332(0xFF), Muted = from332(0xB6);
constexpr std::uint16_t Surface = from332(0x29), Focus = from332(0x4A);
constexpr std::uint16_t Action = from332(0x7E), Yellow = from332(0xFC);

void text(M5Canvas& canvas, int x, int y, const char* value, float size,
          std::uint16_t color = Ink, std::uint16_t background = Background) {
    canvas.setTextSize(size);
    canvas.setTextColor(color, background);
    canvas.setCursor(x, y);
    if (!value) return;
    // Fixed Font4, top-left datum, no wrapping: reject invisible single lines.
    // Keep an extra pixel at the scaled edge for fixed-point rounding.
    if ((y >= canvas.height() || y + canvas.fontHeight() + 1 <= 0)
        && !std::strchr(value, '\n')) return;
    canvas.print(value);
}
void hint(M5Canvas& canvas,int x,int y,const char* value,float size=.55f) {
    canvas.setTextSize(size);
    canvas.fillRoundRect(x-3,y-2,canvas.textWidth(value)+6,std::max(19,int(26*size)+4),3,Surface);
    text(canvas,x,y,value,size,Ink,Surface);
}

void choice(M5Canvas& canvas, int x, int y, int width, HomeText label, bool selected,
            bool primary, std::uint16_t accent) {
    const auto background = primary ? accent : selected ? Focus : Surface;
    canvas.fillRoundRect(x, y, width, 40, 3, background);
    if (selected) {
        canvas.drawRoundRect(x, y, width, 40, 3, Ink);
        canvas.drawRoundRect(x + 1, y + 1, width - 2, 38, 2, Ink);
    }
    const float size = primary ? 0.72f : 0.65f;
    canvas.setTextSize(size);
    text(canvas, x + (width - canvas.textWidth(homeText(label))) / 2,
         y + (40 - static_cast<int>(26 * size)) / 2, homeText(label), size,
         primary ? Background : Ink, background);
}
void listRow(M5Canvas& canvas,int y,const char* label,const char* detail,bool selected,bool enabled) {
    const auto background = selected ? Focus : Background;
    if (selected) {
        canvas.fillRoundRect(8,y,304,32,3,background);
        canvas.drawRoundRect(8,y,304,32,3,Ink);
    }
    const int labelWidth = detail[0] ? 208 : 292;
    canvas.setClipRect(14,y+2,labelWidth,25);
    text(canvas,14,y+2,label,.80f,enabled ? Ink : Muted,background);
    canvas.clearClipRect();
    if (detail[0]) {
        canvas.setTextSize(.55f);
        text(canvas,306-canvas.textWidth(detail),y+7,detail,.55f,Muted,background);
    }
}
bool validMenu(const MenuView& view) {
    if(view.identity.page==MenuPage::Light && ((view.lightTarget!=LocalAction::HudBrightness && view.lightTarget!=LocalAction::TftBrightness)
        || view.brightnessPercent<10 || view.brightnessPercent>100 || view.brightnessPercent%10))return false;
    if(view.rowCount>4 || !std::memchr(view.title,0,sizeof view.title)
        || !std::memchr(view.notice,0,sizeof view.notice) || !std::memchr(view.help,0,sizeof view.help)) return false;
    for(unsigned i=0;i<view.rowCount;++i)
        if(!std::memchr(view.rows[i].label,0,sizeof view.rows[i].label)
            || !std::memchr(view.rows[i].detail,0,sizeof view.rows[i].detail)) return false;
    return true;
}
bool validSetup(const WifiSetupView& view) {
    if(view.page==WifiSetupPage::ConfirmRecovery && (!view.request || !view.label[0] || view.value[0] || view.secret || view.rowCount))return false;
    if(view.confirmCandidate && (!view.inSession || view.page!=WifiSetupPage::CandidateReady || !view.candidateRequest)) return false;
    if(!view.confirmCandidate && view.candidateRequest) return false;
    if(view.rowCount>4 || !std::memchr(view.label,0,sizeof view.label) || !std::memchr(view.value,0,sizeof view.value)) return false;
    for(unsigned i=0;i<view.rowCount;++i)
        if(!std::memchr(view.rows[i].label,0,sizeof view.rows[i].label)
            || !std::memchr(view.rows[i].detail,0,sizeof view.rows[i].detail)) return false;
    return true;
}
bool validAccess(const AccessView& view) {
    if(view.recovery) {
        if(view.identity.page!=AccessPage::Confirm)return false;
        for(const auto& line:view.recoveryLines)if(!line[0] || !std::memchr(line,0,sizeof line))return false;
    }
    return (view.identity.page==AccessPage::Editing || view.identity.page==AccessPage::Confirm || view.identity.page==AccessPage::Result)
        && std::memchr(view.title,0,sizeof view.title) && std::memchr(view.label,0,sizeof view.label)
        && std::memchr(view.value,0,sizeof view.value);
}
bool validDeviceRecovery(const DeviceRecoveryView& view) {
    if(!view.revision || !view.candidate.valid() || view.result==BlobResult::Ok ||
       static_cast<unsigned>(view.result)>static_cast<unsigned>(BlobResult::NoMemory) ||
       !view.title[0] || !std::memchr(view.title,0,sizeof view.title))return false;
    for(const auto& line:view.lines)if(!line[0] || !std::memchr(line,0,sizeof line))return false;
    return true;
}
bool validGuide(const GuideView& view) {
    if(!view.revision || view.topic>=13 || !view.parts || view.parts>=128 || view.part>=view.parts ||
       !view.rows || view.rows>(view.inSession?2u:4u) || !std::memchr(view.title,0,sizeof view.title) ||
       !std::memchr(view.command,0,sizeof view.command))return false;
    for(unsigned i=0;i<view.rows;++i)if(!std::memchr(view.lines[i],0,sizeof view.lines[i]))return false;
    return true;
}
bool validDiagnostic(const DiagnosticDocumentView& view) {
    if(!view.revision || view.kind>DiagnosticDocumentKind::DeviceInfo || !view.pages || view.pages>=128 ||
       view.page>=view.pages || !view.rows || view.rows>(view.inSession?3u:4u) ||
       !view.title[0] || !std::memchr(view.title,0,sizeof view.title))return false;
    for(unsigned n=0;n<view.rows;++n)if(!view.lines[n][0] || !std::memchr(view.lines[n],0,sizeof view.lines[n]))return false;
    return true;
}
const char* hudRailLabel(MenuPage page) {
    switch(page) {
    case MenuPage::Access: return "ACCESS"; case MenuPage::Screens: return "SCREENS";
    case MenuPage::Audio: return "AUDIO"; case MenuPage::Codespace: return "CODESPACE";
    case MenuPage::Help: return "HELP";
    case MenuPage::Confirm: return "CONFIRM"; default: return "TOOLS";
    }
}
void hudRail(M5Canvas& canvas,const char* label,int offset,std::uint16_t color=Focus) {
    // Port of appRail's pooled upright Font4 glyphs. Read the pinned font's
    // existing metadata instead of duplicating its glyph tables in flash.
    const int count=std::strlen(label);
    const int height=count>=8?10:count>6?12:14, step=height+2;
    const int top=2+(109-count*step)/2;
    canvas.fillRoundRect(1,2+offset,25,109,2,color);
    const auto& font=fonts::Font4;
    const auto table=static_cast<const std::uint8_t* const*>(font.void_chartbl);
    for(int i=0;i<count;++i) {
        const unsigned glyph=static_cast<unsigned char>(label[i])-32;
        const int sourceWidth=font.widthtbl[glyph];
        const int width=std::min(14,std::max(1,sourceWidth*height/26));
        bool pixels[14*14]{}; const auto* runs=table[glyph]; int source=0;
        while(source<sourceWidth*26) {
            const auto run=*runs++; const int end=std::min(sourceWidth*26,source+(run&127)+1);
            if(run&128) for(int at=source;at<end;++at)
                pixels[(at/sourceWidth*height/26)*width+(at%sourceWidth*width/sourceWidth)]=true;
            source=end;
        }
        const int x=1+(25-width)/2;
        for(int y=0;y<height;++y) for(int col=0;col<width;++col)
            if(pixels[y*width+col]) canvas.drawPixel(x+col,top+i*step+y+offset,Ink);
    }
}
int hudScroll(M5Canvas& canvas,const char* value,std::uint32_t elapsed,float size=.80f) {
    canvas.setTextSize(size);
    const int overflow=canvas.textWidth(value)-194;
    if(overflow>0) {
        const auto travel=(static_cast<std::uint32_t>(overflow)*1000+17)/18;
        const auto phase=elapsed%(4200+travel);
        if(phase>1800) return std::min(overflow,static_cast<int>((std::uint64_t(phase-1800)*18)/1000));
    }
    return 0;
}
void hudTextRow(M5Canvas& canvas,unsigned row,const char* value,float size,std::uint16_t color,int scroll,int offset) {
    const int y=2+static_cast<int>(row)*23+offset;
    canvas.setClipRect(38,y,194,21);
    text(canvas,38-scroll,y,value,size,color);
    canvas.clearClipRect();
    canvas.drawFastHLine(37,y+21,197,from332(0x49));
}
void hudRow(M5Canvas& canvas,unsigned row,const char* value,bool selected,bool enabled,
            std::uint32_t elapsed,int offset) {
    const int scroll=selected?hudScroll(canvas,value,elapsed):0;
    if(selected) canvas.fillRect(29,2+static_cast<int>(row)*23+offset,3,20,Action);
    hudTextRow(canvas,row,value,.80f,enabled?(selected?Action:Ink):Muted,scroll,offset);
}
void hudFooter(M5Canvas& canvas,const MenuView& view,int offset) {
    const auto orange=from332(0xEC);
    if(view.identity.page==MenuPage::Confirm) text(canvas,31,96+offset,"Enter: confirm",.58f,Action);
    else {
        canvas.fillTriangle(39,99+offset,34,107+offset,44,107+offset,orange);
        canvas.fillTriangle(54,99+offset,64,99+offset,59,107+offset,orange);
        char position[24]; std::snprintf(position,sizeof position,"%u/%u",view.position+1,view.total);
        text(canvas,76,96+offset,position,.55f,Muted);
        const auto selected=std::find_if(view.rows,view.rows+view.rowCount,[](const auto& row){return row.selected;});
        const bool adjust=selected!=view.rows+view.rowCount && (selected->action==LocalAction::Volume
            || selected->action==LocalAction::MicGain || selected->action==LocalAction::OutputGain);
        text(canvas,view.saveFailed || adjust?113:137,96+offset,view.saveFailed?"Save failed":adjust?", -  / +":"Enter",.55f,view.saveFailed?Yellow:Ink);
    }
    text(canvas,210,96+offset,"esc",.58f,orange);
}
void hudDocumentLines(M5Canvas& canvas,const char* value,int offset) {
    // Same word/long-word wrapping policy as the reference hudWrap. Both
    // Bounded by the largest local document label (80 characters).
    char line[81]{},word[81]{}; unsigned length=0,wordLength=0,row=1;
    const auto flushWord=[&] {
        if(!wordLength || row>=4) { wordLength=0; return; }
        char combined[162]{}; std::snprintf(combined,sizeof combined,"%s%s",line,word);
        canvas.setTextSize(.80f);
        if(length && canvas.textWidth(combined)>194) {
            hudRow(canvas,row++,line,false,true,0,offset); length=0; line[0]=0;
        }
        for(unsigned i=0;i<wordLength && row<4;++i) {
            line[length]=word[i]; line[length+1]=0;
            if(length && canvas.textWidth(line)>194) {
                line[length]=0; hudRow(canvas,row++,line,false,true,0,offset); length=0;
            }
            if(row<4) { line[length++]=word[i]; line[length]=0; }
        }
        wordLength=0; word[0]=0;
    };
    for(const char* p=value;*p && row<4;++p) {
        if(*p==' ') { flushWord(); if(length && length<80) { line[length++]=' '; line[length]=0; } }
        else if(wordLength<80) { word[wordLength++]=*p; word[wordLength]=0; }
    }
    flushWord();
    if(length && row<4) hudRow(canvas,row,line,false,true,0,offset);
}

// Physical key diagrams ported from the executing PhysicalKeys/AppNavigationView.
void hudKey(M5Canvas& c,Key key,int x,int y,int offset,int width=23,int height=19,bool active=false,bool indicator=false) {
    const char character[]{keycapText(key,key>=Key::A && key<=Key::Z),0};
    const char* label=character;
    switch(key) {
    case Key::Grave: label="esc"; break;
    case Key::Tab: label="tab"; break;
    case Key::Fn: label="fn"; break;
    case Key::Case: label="Aa"; break;
    case Key::Control: label="ctrl"; break;
    case Key::Option: label="opt"; break;
    case Key::Alt: label="alt"; break;
    case Key::Backspace: case Key::Enter: case Key::Space: label=""; break;
    default: break;
    }
    const auto orange=from332(0xEC),blue=from332(0x33),fnFace=from332(0xC4),aaFace=from332(0x0F);
    const bool colored=key==Key::Grave || key==Key::Fn || key==Key::Case || key==Key::Option,filled=colored && (!indicator || active);
    const auto face=key==Key::Case?aaFace:key==Key::Grave || key==Key::Fn?fnFace:from332(0x3A);
    const auto bg=filled?face:Background,fg=filled?(key==Key::Option?Background:Ink):colored?(key==Key::Case?blue:key==Key::Option?from332(0x3A):orange):Ink;
    y+=offset;c.fillRect(x,y,width,height,bg);
    if(key==Key::Semicolon)c.fillTriangle(x+width/2,y+4,x+5,y+height-4,x+width-5,y+height-4,orange);
    else if(key==Key::Period)c.fillTriangle(x+5,y+4,x+width-5,y+4,x+width/2,y+height-4,orange);
    else if(key==Key::Comma)c.fillTriangle(x+4,y+height/2,x+width-4,y+4,x+width-4,y+height-4,orange);
    else if(key==Key::Slash)c.fillTriangle(x+width-4,y+height/2,x+4,y+4,x+4,y+height-4,orange);
    else if(key==Key::Enter) {
        c.drawLine(x+width-7,y+5,x+width-7,y+12,fg);c.drawLine(x+width-7,y+12,x+6,y+12,fg);
        c.drawLine(x+6,y+12,x+11,y+7,fg);c.drawLine(x+6,y+12,x+11,y+17,fg);
    } else if(key==Key::Space) {
        c.drawLine(x+5,y+8,x+5,y+15,fg);c.drawLine(x+5,y+15,x+width-5,y+15,fg);c.drawLine(x+width-5,y+15,x+width-5,y+8,fg);
    } else text(c,x+2,y+2,label,key==Key::Grave || height<21?.65f:.75f,fg,bg);
    if(key==Key::Minus || key==Key::Equal || key==Key::LeftBracket || key==Key::RightBracket) text(c,x+width-11,y+1,key==Key::Minus?"_":key==Key::Equal?"+":key==Key::LeftBracket?"{":"}",.55f,blue,bg);
    if(active && !indicator)c.fillRect(x,y+height-2,width,2,blue);
}
void hudShiftMap(M5Canvas& canvas, int offset) {
    const auto blue = from332(0x33);
    static constexpr Key digitKeys[]{
        Key::Digit1, Key::Digit2, Key::Digit3, Key::Digit4, Key::Digit5, Key::Digit6,
        Key::Digit7, Key::Digit8, Key::Digit9, Key::Digit0, Key::Minus, Key::Equal,
    };
    for (unsigned i = 0; i < std::size(digitKeys); ++i) {
        const char shifted[]{keycapText(digitKeys[i], true), 0};
        const char primary[]{keycapText(digitKeys[i], false), 0};
        text(canvas, 31+i*17, 36+offset, shifted, .65f, blue);
        text(canvas, 31+i*17, 53+offset, primary, .55f);
    }
    static constexpr Key symbolKeys[]{
        Key::Grave, Key::LeftBracket, Key::RightBracket, Key::Backslash, Key::Semicolon,
        Key::Quote, Key::Comma, Key::Period, Key::Slash,
    };
    for (unsigned i = 0; i < std::size(symbolKeys); ++i) {
        const char shifted[]{keycapText(symbolKeys[i], true), 0};
        const char primary[]{keycapText(symbolKeys[i], false), 0};
        text(canvas, 31+i*20, 72+offset, shifted, .65f, blue);
        text(canvas, 31+i*20, 91+offset, primary, .50f);
    }
    text(canvas, 211, 72+offset, "A-Z", .50f, blue);
    text(canvas, 211, 91+offset, "a-z", .50f);
}
void hudShortcuts(M5Canvas& c,unsigned mods,bool fn,int offset) {
    struct Shortcut {const char* action;const char* keys;};
    static constexpr Shortcut ctrl[]{{"Copy","Ctrl+C"},{"Paste","Ctrl+V"},{"Cut","Ctrl+X"},{"Select all","Ctrl+A"},{"Undo","Ctrl+Z"},{"Save","Ctrl+S"}};
    static constexpr Shortcut alt[]{{"Windows","Alt+Tab"},{"Window menu","Alt+Space"},{"Close","Alt+F4"},{"Move","Alt+F7"}};
    static constexpr Shortcut altFn[]{{"Close","Alt+F4"},{"Move","Alt+F7"},{"Resize","Alt+F8"},{"Hide","Alt+F9"},{"Maximize","Alt+F10"},{"Full screen","Alt+F11"}};
    static constexpr Shortcut super[]{{"Files","Super+E"},{"Run","Super+R"},{"Displays","Super+P"},{"Same app","Super+Tab"}};
    static constexpr Shortcut ctrlShift[]{{"Term. copy","Ctrl+Shift+C"},{"Term. paste","Ctrl+Shift+V"},{"Redo","Ctrl+Shift+Z"},{"Reopen tab","Ctrl+Shift+T"}};
    static constexpr Shortcut ctrlAlt[]{{"Terminal","Ctrl+Alt+T"},{"Desktop","Ctrl+Alt+D"},{"Left area","Ctrl+Alt+Left"},{"Right area","Ctrl+Alt+Right"}};
    static constexpr Shortcut altShift[]{{"Previous win.","Alt+Shift+Tab"},{"Lower","Alt+Shift+PgDn"},{"Raise","Alt+Shift+PgUp"}};
    if((mods&8) && fn) {
        text(c,31,41+offset,"Super + Fn",.72f);text(c,31,65+offset,"Fn off: letters and Tab",.58f,Yellow);
        hudKey(c,Key::Fn,31,87,offset,25,20,true,true);text(c,66,90+offset,"Super retained",.60f);return;
    }
    const Shortcut* items=nullptr;int count=0;
    switch(mods) {
    case 1:items=ctrl;count=6;break;case 2:items=fn?altFn:alt;count=fn?6:4;break;
    case 8:items=super;count=4;break;case 5:items=ctrlShift;count=4;break;case 3:items=ctrlAlt;count=4;break;
    case 6:items=fn?altShift+1:altShift;count=fn?2:3;break;default:break;
    }
    if(!items) {
        char names[32]{};const char* labels[]{"Ctrl","Alt","Shift","Super"};
        for(unsigned i=0;i<4;++i)if(mods&(1u<<i)) {if(names[0])std::strcat(names," + ");std::strcat(names,labels[i]);}
        text(c,31,43+offset,names,.60f);text(c,31,78+offset,"Free combination",.66f,Muted);return;
    }
    const int columns=count>4?3:2,step=columns==3?69:106;
    // These are the source's read-only OS/app examples, never CS OS actions.
    text(c,31,35+offset,(mods==1 || mods==5)?"Active app: examples":"XFCE: configured bindings",.55f,Muted);
    c.drawFastHLine(29,82+offset,205,from332(0x49));
    for(int i=1;i<columns;++i)c.drawFastVLine(25+i*step,51+offset,62,from332(0x49));
    for(int i=0;i<count;++i) {
        const int x=31+i%columns*step,y=(i<columns?51:83)+offset;
        c.setTextSize(.58f);const float size=c.textWidth(items[i].action)>step-6?.50f:.58f;
        text(c,x,y,items[i].action,size);text(c,x,y+16,items[i].keys,.55f,mods&4?from332(0x33):Action);
    }
}
} // namespace

struct LocalRasterizer::Impl {
    M5Canvas canvas;
    bool allocated = false;
    bool prepare() {
        if (allocated) return true;
        canvas.setPsram(false);
        canvas.setColorDepth(16);
        allocated = canvas.createSprite(320, MaxTftRows) != nullptr;
        canvas.setFont(&fonts::Font4);
        canvas.setTextWrap(false, false);
        return allocated;
    }
};

LocalRasterizer::LocalRasterizer() = default;
LocalRasterizer::~LocalRasterizer() { delete impl_; }
unsigned LocalRasterizer::guideTextWidth(const char* value,bool small) {
    if(!value)return 0;
    // This measurement seam is called only by the single application owner.
    // Keep the M5GFX object off the nested navigation/font call stack.
    static M5Canvas measure;measure.setFont(&fonts::Font4);measure.setTextSize(small?.80f:.90f);
    const auto width=measure.textWidth(value);
    return width>0?static_cast<unsigned>(width):0;
}
bool LocalRasterizer::render(const DiagnosticDocumentView& view,unsigned top,unsigned rows,std::uint8_t* wire,std::size_t capacity) {
    if(view.inSession || !validDiagnostic(view) || !prepare(top,rows,wire,capacity))return false;
    auto& canvas=impl_->canvas;const int offset=-int(top);
    text(canvas,8,3+offset,view.title,.90f,Action);canvas.drawFastHLine(8,33+offset,304,Muted);
    for(unsigned n=0;n<view.rows;++n)text(canvas,14,43+int(n)*38+offset,view.lines[n],.90f);
    for(const auto& key:diagnosticControls(view)) {
        if(key.key==Key::None)continue;
        hudKey(canvas,key.key,key.x,key.y,offset,key.width,key.height);
    }
    char position[16];std::snprintf(position,sizeof position,"%u/%u",view.page+1,view.pages);text(canvas,76,214+offset,position,.65f,Muted);
    pack(rows,wire);return true;
}
bool LocalRasterizer::renderHud(const DiagnosticDocumentView& view,std::uint32_t,unsigned top,unsigned rows,
                                 std::uint16_t* pixels,std::size_t capacity) {
    if(!view.inSession || !validDiagnostic(view) || !pixels || top>=113 || !rows || rows>6 ||
       rows>113-top || capacity<240*rows || !prepareCanvas())return false;
    auto& canvas=impl_->canvas;const int offset=-int(top);
    hudRail(canvas,view.kind==DiagnosticDocumentKind::Events?"LOG":view.kind==DiagnosticDocumentKind::DeviceInfo?"INFO":"STATUS",offset);
    hudTextRow(canvas,0,view.title,.80f,Action,0,offset);
    for(unsigned n=0;n<view.rows;++n)hudTextRow(canvas,n+1,view.lines[n],.80f,Ink,0,offset);
    hudKey(canvas,Key::Semicolon,31,96,offset,17,15);hudKey(canvas,Key::Period,51,96,offset,17,15);
    char position[16];std::snprintf(position,sizeof position,"%u/%u",view.page+1,view.pages);text(canvas,76,96+offset,position,.55f,Muted);
    text(canvas,210,96+offset,"esc",.58f,from332(0xEC));
    packHud(rows,pixels);
    return true;
}
bool LocalRasterizer::render(const GuideView& view,unsigned top,unsigned rows,std::uint8_t* wire,std::size_t capacity) {
    if(view.inSession || !validGuide(view) || !prepare(top,rows,wire,capacity))return false;
    auto& canvas=impl_->canvas;const int offset=-int(top);
    text(canvas,8,8+offset,view.title,.95f);canvas.drawFastHLine(8,40+offset,304,Muted);
    text(canvas,8,52+offset,view.command,.90f,Action);
    for(unsigned i=0;i<view.rows;++i)text(canvas,14,87+int(i)*27+offset,view.lines[i],.90f);
    for(const auto& key:guideControls(view)) {
        hudKey(canvas,key.key,key.x,key.y,offset,key.width,key.height);
    }
    char position[16];std::snprintf(position,sizeof position,"%u/13",view.topic+1);text(canvas,64,218+offset,position,.65f,Muted);
    std::snprintf(position,sizeof position,"%u/%u",view.part+1,view.parts);text(canvas,191,218+offset,position,.65f,Muted);
    pack(rows,wire);return true;
}
bool LocalRasterizer::renderHud(const GuideView& view,std::uint32_t,unsigned top,unsigned rows,std::uint16_t* pixels,std::size_t capacity) {
    if(!view.inSession || !validGuide(view) || !pixels || top>=113 || !rows || rows>6 || rows>113-top || capacity<240*rows || !prepareCanvas())return false;
    auto& canvas=impl_->canvas;const int offset=-int(top);
    hudRail(canvas,"GUIDE",offset);hudTextRow(canvas,0,view.title,.65f,Muted,0,offset);
    hudTextRow(canvas,1,view.command,.80f,Action,0,offset);
    for(unsigned i=0;i<view.rows;++i)hudTextRow(canvas,i+2,view.lines[i],.80f,Ink,0,offset);
    hudKey(canvas,Key::Semicolon,31,96,offset,17,15);hudKey(canvas,Key::Period,51,96,offset,17,15);
    hudKey(canvas,Key::Comma,120,96,offset,17,15);hudKey(canvas,Key::Slash,140,96,offset,17,15);
    char position[16];std::snprintf(position,sizeof position,"%u/13",view.topic+1);text(canvas,76,96+offset,position,.55f,Muted);
    std::snprintf(position,sizeof position,"%u/%u",view.part+1,view.parts);text(canvas,161,96+offset,position,.55f,Muted);
    text(canvas,210,96+offset,"esc",.58f,from332(0xEC));
    packHud(rows,pixels);
    return true;
}

bool LocalRasterizer::prepare(unsigned top, unsigned rows, std::uint8_t* wire, std::size_t capacity) {
    if (!wire || top >= 240 || rows == 0 || rows > MaxTftRows || rows > 240 - top || capacity < 320 * rows * 2) return false;
    return prepareCanvas();
}
bool LocalRasterizer::prepareCanvas() {
    if (!impl_) impl_ = new (std::nothrow) Impl;
    if (!impl_ || !impl_->prepare()) return false;
    impl_->canvas.clearClipRect();
    impl_->canvas.fillScreen(Background);
    return true;
}

bool LocalRasterizer::render(const CalibrationView& view,unsigned top,unsigned rows,std::uint8_t* wire,std::size_t capacity) {
    using Stage=PenCalibrationStage;using Text=CalibrationText;
    const auto& pen=view.pen;
    const bool target=pen.stage==Stage::Fitting || pen.stage==Stage::Checking;
    if(!view.revision)return false;
    if(view.replaceDamaged && (view.offer || pen.stage!=Stage::Review))return false;
    if(!view.offer) {
        if(!pen.run)return false;
        if(target) {
            if(!pen.target || pen.total!=(pen.stage==Stage::Fitting?9u:8u) || pen.position>=pen.total ||
               !std::isfinite(pen.crosshair.x) || !std::isfinite(pen.crosshair.y) ||
               pen.crosshair.x<7 || pen.crosshair.x>312 || pen.crosshair.y<7 || pen.crosshair.y>232)return false;
        }else if(pen.stage==Stage::Review) {
            if(pen.target || pen.errors.count!=8 || !std::isfinite(pen.errors.rms) || !std::isfinite(pen.errors.maximum) ||
               pen.errors.rms<0 || pen.errors.maximum<0)return false;
        }else if(pen.stage!=Stage::FitFailed)return false;
    }
    if(!prepare(top,rows,wire,capacity))return false;
    auto& canvas=impl_->canvas;const int offset=-int(top);
    const auto label=[&](Text word,int x,int y,float size,std::uint16_t color=Ink) {
        text(canvas,x,y+offset,calibrationText(word),size,color);
    };
    if(view.offer) {
        label(Text::Title,14,14,.85f,Action);
        label(view.connectRequested?Text::Intro:Text::Manual,14,54,.70f);
        if(view.connectRequested)label(Text::Keyboard,14,79,.65f);
        listRow(canvas,119+offset,calibrationText(Text::Calibrate),"",!view.skipSelected,true);
        listRow(canvas,165+offset,calibrationText(view.connectRequested?Text::Continue:Text::Back),"",view.skipSelected,true);
        hint(canvas,8,219+offset,calibrationText(Text::OfferHelp));
    }else if(target) {
        const int x=int(pen.crosshair.x),y=int(pen.crosshair.y);
        canvas.drawCircle(x,y+offset,4,Action);canvas.drawFastHLine(x-7,y+offset,15,Action);
        canvas.drawFastVLine(x,y-7+offset,15,Action);
        const int info=y<80?166:8;char progress[48];
        std::snprintf(progress,sizeof progress,calibrationText(Text::Progress),
            view.restarted && pen.stage==Stage::Fitting && !pen.position?"Restarted":
            calibrationText(pen.stage==Stage::Fitting?Text::Stylus:Text::Check),pen.position+1,pen.total);
        text(canvas,8,info+offset,progress,.75f,Action);
        text(canvas,231,info+3+offset,"Not saved",.55f,Yellow);
        label(pen.acquired?Text::Release:pen.retry?Text::Retry:Text::Hold,8,info+26,.65f);
        hint(canvas,8,(y<80?219:info+54)+offset,calibrationText(Text::RunHelp));
    }else if(view.replaceDamaged) {
        label(Text::ReplaceTitle,14,14,.68f,Yellow);
        label(Text::ReplaceScope,14,59,.60f);label(Text::OtherSettings,14,87,.60f);
        if(pen.saveResult!=BlobResult::Ok && pen.saveResult!=BlobResult::Corrupt)
            label(Text::SaveFailed,14,131,.65f,Yellow);
        label(Text::ReplaceHelp,14,170,.65f);label(Text::Repeat,14,203,.65f,Muted);
    }else if(pen.stage==Stage::Review) {
        label(Text::Review,14,14,.80f,Action);char measured[64];
        if(pen.saveResult==BlobResult::Ok)text(canvas,14,51+offset,"Not saved yet",.80f,Yellow);
        std::snprintf(measured,sizeof measured,calibrationText(Text::Rms),pen.errors.rms);text(canvas,14,87+offset,measured,.75f);
        std::snprintf(measured,sizeof measured,calibrationText(Text::Maximum),pen.errors.maximum);text(canvas,14,115+offset,measured,.75f);
        const bool blocked=pen.saveResult==BlobResult::Corrupt || pen.saveResult==BlobResult::Incompatible;
        if(pen.saveResult!=BlobResult::Ok)label(blocked?Text::StorageInvalid:Text::SaveFailed,14,51,.65f,Yellow);
        hint(canvas,14,164+offset,calibrationText(blocked?Text::DiscardHelp:Text::SaveHelp),.85f);
        hint(canvas,14,213+offset,calibrationText(Text::Repeat));
    }else {
        label(Text::Invalid,14,40,.85f,Yellow);label(Text::RunHelp,14,120,.65f);
    }
    pack(rows,wire);return true;
}
bool LocalRasterizer::render(const HomeView& view, unsigned top, unsigned rows,
                            std::uint8_t* wire, std::size_t capacity) {
    if (!std::memchr(view.network, '\0', sizeof view.network) || !std::memchr(view.notice,'\0',sizeof view.notice)
        || !prepare(top, rows, wire, capacity)) return false;
    auto& canvas = impl_->canvas;
    const int offset = -static_cast<int>(top);
    text(canvas, 12, 8 + offset, homeText(HomeText::Brand), .67f, Action);
    text(canvas, 12, 30 + offset, homeText(HomeText::Title), 1.02f);
    const bool changing=view.phase==HomePhase::ChangingNetwork,restoring=view.phase==HomePhase::RestoringNetwork;
    const bool disconnecting=view.phase==HomePhase::DisconnectingNetwork;
    const char* network = changing?homeText(HomeText::ChangingNetwork):restoring?homeText(HomeText::RestoringNetwork):
        disconnecting?homeText(HomeText::DisconnectingNetwork):view.online
        ? (view.network[0] ? view.network : homeText(HomeText::Connected)) : homeText(HomeText::Offline);
    const char* values[]{network, homeText(homeHostText(view)), homeText(homeDesktopText(view))};
    const HomeText labels[]{HomeText::Wifi, HomeText::Codespace, HomeText::Desktop};
    for (int row = 0; row < 3; ++row) {
        const int y = 68 + row * 26 + offset;
        text(canvas, 12, y + 2, homeText(labels[row]), .70f, Muted);
        const auto color = (row == 0 && !view.online) || (row == 2 && view.phase == HomePhase::AccessRejected)
            ? Yellow : Ink;
        canvas.setClipRect(116, y, 193, 23);
        text(canvas, 116, y + 2, values[row], .70f, color);
        canvas.clearClipRect();
    }
    text(canvas,8,151+offset,view.notice,.60f,Yellow);
    if (view.primaryEnabled) {
        choice(canvas, 8, 174 + offset, 179, homePrimaryText(view), view.focus == HomeFocus::Primary,
               true, view.phase == HomePhase::AccessRejected ? Yellow : Action);
    } else {
        text(canvas, 12, 183 + offset, homeText(homePrimaryText(view)), .72f, Muted);
    }
    if(view.manageEnabled) choice(canvas, 197, 174 + offset, 115, HomeText::Manage, view.focus == HomeFocus::Manage, false, Action);
    const bool connecting=view.phase==HomePhase::ConnectingDesktop || view.phase==HomePhase::AuthenticatingDesktop;
    const bool closing=view.phase==HomePhase::ClosingDesktop;
    const auto footer=(changing || connecting)?HomeText::CancelNetworkHelp:closing?HomeText::ClosingDesktop:
        (restoring || disconnecting)?HomeText::WaitNetworkHelp:HomeText::Footer;
    hint(canvas,8,219+offset,homeText(footer));
    canvas.setTextSize(.50f);
    if(!changing && !restoring && !disconnecting && !connecting && !closing)
        text(canvas, 312 - canvas.textWidth(homeText(HomeText::Refresh)), 219 + offset,
             homeText(HomeText::Refresh), .50f, Muted);
    pack(rows, wire);
    return true;
}

void LocalRasterizer::packHud(unsigned rows,std::uint16_t* pixels) {
    // Pinned M5GFX16-bit sprites already hold high-byte-first RGB565. The HUD
    // needs numeric565 and only240 columns of the shared320-column sprite.
    const auto* source=static_cast<const std::uint8_t*>(impl_->canvas.getBuffer());
    for(unsigned y=0;y<rows;++y)for(unsigned x=0;x<240;++x) {
        const auto* pixel=source+(y*320+x)*2;
        const auto value=std::uint16_t((unsigned(pixel[0])<<8)|pixel[1]);
        if(comparing_ && *pixels!=value)different_=true;
        *pixels++=value;
    }
}
void LocalRasterizer::pack(unsigned rows, std::uint8_t* wire) {
    // Same representation as the SPI wire. Use the existing sprite's storage
    // in bulk, rather than a graphics API dispatch for every individual pixel.
    const auto* source=impl_->canvas.getBuffer();
    const auto bytes=std::size_t(rows)*320*2;
    if(comparing_ && std::memcmp(wire,source,bytes))different_=true;
    std::memcpy(wire,source,bytes);
}

bool LocalRasterizer::render(const WifiSetupView& view, unsigned top, unsigned rows,
                            std::uint8_t* wire, std::size_t capacity) {
    if(view.inSession || !validSetup(view)) return false;
    if (!prepare(top, rows, wire, capacity)) return false;
    auto& canvas = impl_->canvas;
    const int offset = -static_cast<int>(top);
    text(canvas, 8, 3 + offset, wifiText(view.title), .85f, Action);
    canvas.drawFastHLine(8, 33 + offset, 304, Muted);
    const bool editing = view.page == WifiSetupPage::Name || view.page == WifiSetupPage::Password;
    if (editing) {
        canvas.setClipRect(8, 48 + offset, 304, 25);
        text(canvas, 8, 48 + offset, view.label, .80f);
        canvas.clearClipRect();
        canvas.fillRoundRect(8, 112 + offset, 304, 34, 3, Surface);
        canvas.drawFastHLine(12, 143 + offset, 296, Action);
        char tail[66]{};
        std::snprintf(tail, sizeof tail, "%s_", view.value);
        const char* shown = tail;
        canvas.setTextSize(.90f);
        while (shown[0] && canvas.textWidth(shown) > 288) ++shown;
        canvas.setClipRect(14, 115 + offset, 288, 25);
        text(canvas, 14, 115 + offset, shown, .90f, Ink, Surface);
        canvas.clearClipRect();
    } else if(view.page==WifiSetupPage::ConfirmRecovery) {
        text(canvas,8,60+offset,wifiText(WifiText::DamagedArchive),.65f,Ink);
        canvas.setClipRect(8,98+offset,304,25);text(canvas,8,98+offset,view.label,.65f,Ink);canvas.clearClipRect();
        text(canvas,8,136+offset,wifiText(WifiText::OtherArchivesKept),.65f,Ink);
    } else if (view.page == WifiSetupPage::ConfirmForget || view.page == WifiSetupPage::CandidateReady) {
        canvas.setClipRect(8, 48 + offset, 304, 25);
        text(canvas, 8, 48 + offset, view.label, .80f);
        canvas.clearClipRect();
        if (view.page == WifiSetupPage::ConfirmForget)
            text(canvas, 8, 112 + offset, wifiText(WifiText::ConfirmHelp), .65f, Yellow);
    } else if (view.page == WifiSetupPage::Scanning) {
        text(canvas, 8, 82 + offset, wifiText(WifiText::ScanWait), .80f, Muted);
    } else {
        for (unsigned i = 0; i < view.rowCount; ++i) {
            const auto& row = view.rows[i];
            const int y = LocalListTop + LocalListPitch * static_cast<int>(i) + offset;
            listRow(canvas,y,row.label,row.detail,row.selected,true);
        }
    }
    const auto notice = view.notice != WifiText::None ? view.notice
        : view.truncated && view.page == WifiSetupPage::Networks ? WifiText::Limited : WifiText::None;
    text(canvas, 8, 194 + offset, wifiText(notice), .50f, notice == WifiText::None ? Muted : Yellow);
    hint(canvas,8,219+offset,wifiText(view.help));
    if (view.total) {
        char position[24];
        std::snprintf(position, sizeof position, "%u/%u", view.position + 1, view.total);
        canvas.setTextSize(.50f);
        text(canvas, 312 - canvas.textWidth(position), 219 + offset, position, .50f, Muted);
    }
    pack(rows, wire);
    return true;
}
bool LocalRasterizer::render(const AccessView& view,unsigned top,unsigned rows,std::uint8_t* wire,std::size_t capacity) {
    if(view.inSession || !validAccess(view) || !prepare(top,rows,wire,capacity)) return false;
    auto& canvas=impl_->canvas; const int offset=-static_cast<int>(top);
    text(canvas,8,3+offset,view.title,.85f,Action); canvas.drawFastHLine(8,33+offset,304,Muted);
    const bool editing=view.identity.page==AccessPage::Editing;
    if(view.recovery) {
        for(unsigned i=0;i<3;++i)text(canvas,8,60+int(i)*38+offset,view.recoveryLines[i],.65f,Ink);
    }else {
        canvas.setClipRect(8,48+offset,304,25);
        text(canvas,8,48+offset,view.label,editing?.80f:.65f); canvas.clearClipRect();
    }
    if(editing) {
        canvas.fillRoundRect(8,112+offset,304,34,3,Surface); canvas.drawFastHLine(12,143+offset,296,Action);
        char cursor[67]{}; std::snprintf(cursor,sizeof cursor,"%s_",view.value); const char* tail=cursor;
        canvas.setTextSize(.90f); while(tail[0] && canvas.textWidth(tail)>288) ++tail;
        canvas.setClipRect(14,115+offset,288,25); text(canvas,14,115+offset,tail,.90f,Ink,Surface); canvas.clearClipRect();
    }
    const char* help=editing?"Enter: continue    Opt: cancel":
        view.identity.page==AccessPage::Confirm?"Enter: confirm    Opt: cancel":"Any key: back";
    hint(canvas,8,219+offset,help); pack(rows,wire); return true;
}
bool LocalRasterizer::renderHud(const AccessView& view,std::uint32_t elapsed,unsigned top,unsigned rows,
                               std::uint16_t* pixels,std::size_t capacity) {
    if(!view.inSession || !validAccess(view) || !pixels || top>=113 || rows==0 || rows>6
        || rows>113-top || capacity<240*rows || !prepareCanvas()) return false;
    auto& canvas=impl_->canvas; const int offset=-static_cast<int>(top);
    const bool editing=view.identity.page==AccessPage::Editing,confirm=view.identity.page==AccessPage::Confirm;
    hudRail(canvas,editing?"ACCESS":confirm?"CONFIRM":"STATUS",offset);
    hudTextRow(canvas,0,view.title,view.recovery?.65f:.80f,Action,view.recovery?0:hudScroll(canvas,view.title,elapsed),offset);
    if(editing) {
        hudTextRow(canvas,1,view.label,.80f,Ink,hudScroll(canvas,view.label,elapsed),offset);
        char cursor[67]{}; std::snprintf(cursor,sizeof cursor,"%s_",view.value); const char* tail=cursor;
        canvas.setTextSize(.80f); while(tail[0] && canvas.textWidth(tail)>194) ++tail;
        hudTextRow(canvas,2,tail,.80f,Ink,0,offset);
        hudTextRow(canvas,3,"Enter: continue",.65f,Muted,0,offset);
        text(canvas,31,96+offset,"Values visible",.55f,Muted);
        text(canvas,137,96+offset,"Enter: OK",.55f,Ink); text(canvas,210,96+offset,"Opt",.58f,from332(0xEC));
    } else {
        if(view.recovery) {
            for(unsigned i=0;i<3;++i)hudTextRow(canvas,i+1,view.recoveryLines[i],.65f,Ink,0,offset);
        }else hudDocumentLines(canvas,view.label,offset);
        if(confirm) { MenuView footer; footer.identity.page=MenuPage::Confirm; hudFooter(canvas,footer,offset); }
        else text(canvas,38,96+offset,"Any key: back",.55f,Muted);
    }
    packHud(rows,pixels);
    return true;
}
bool LocalRasterizer::render(const DeviceRecoveryView& view,unsigned top,unsigned rows,std::uint8_t* wire,std::size_t capacity) {
    if(view.inSession || !validDeviceRecovery(view) || !prepare(top,rows,wire,capacity))return false;
    auto& canvas=impl_->canvas;const int offset=-static_cast<int>(top);
    text(canvas,8,3+offset,view.title,.85f,Action);canvas.drawFastHLine(8,33+offset,304,Muted);
    for(unsigned i=0;i<3;++i)text(canvas,8,60+int(i)*38+offset,view.lines[i],.65f,Ink);
    hint(canvas,8,219+offset,"Enter: replace    Opt: cancel");pack(rows,wire);return true;
}
bool LocalRasterizer::renderHud(const DeviceRecoveryView& view,std::uint32_t,unsigned top,unsigned rows,
                               std::uint16_t* pixels,std::size_t capacity) {
    if(!view.inSession || !validDeviceRecovery(view) || !pixels || top>=113 || !rows || rows>6 ||
       rows>113-top || capacity<240*rows || !prepareCanvas())return false;
    auto& canvas=impl_->canvas;const int offset=-static_cast<int>(top);
    hudRail(canvas,"CONFIRM",offset);hudTextRow(canvas,0,view.title,.65f,Action,0,offset);
    for(unsigned i=0;i<3;++i)hudTextRow(canvas,i+1,view.lines[i],.65f,Ink,0,offset);
    text(canvas,38,96+offset,"Enter: replace",.55f,Ink);text(canvas,210,96+offset,"Opt",.58f,from332(0xEC));
    packHud(rows,pixels);
    return true;
}
bool LocalRasterizer::render(const MenuView& view,unsigned top,unsigned rows,std::uint8_t* wire,std::size_t capacity) {
    if (view.identity.context.inSession || !validMenu(view)) return false;
    if (!prepare(top,rows,wire,capacity)) return false;
    auto& canvas=impl_->canvas; const int offset=-static_cast<int>(top);
    canvas.setClipRect(8,3+offset,220,26);
    text(canvas,8,3+offset,view.title,.85f,Action);canvas.clearClipRect();
    canvas.drawFastHLine(8,33+offset,304,Muted);
    const auto controls=[&] {
        for(const auto& control:menuControls(view)) {
            if(control.key==Key::None)continue;
            if(control.height==42) {
                const auto color=control.key==Key::Enter?Yellow:Surface;
                canvas.fillRoundRect(control.x,control.y+offset,control.width,control.height,3,color);
                canvas.drawRoundRect(control.x,control.y+offset,control.width,control.height,3,Ink);
                text(canvas,control.x+12,control.y+12+offset,control.label,.70f,control.key==Key::Enter?Background:Ink,color);
            }else {
                const int width=control.width==90?28:control.width;
                hudKey(canvas,control.key,control.x,control.y,offset,width,control.height);
                if(control.label[0])text(canvas,control.x+37,control.y+5+offset,control.label,.65f,Muted);
            }
        }
    };
    if(view.identity.page==MenuPage::Light) {
        char value[8];std::snprintf(value,sizeof value,"%u%%",view.brightnessPercent);
        text(canvas,12,74+offset,value,1.30f,view.saveFailed?Yellow:Ink);
        for(unsigned i=0;i<10;++i)canvas.fillRect(12+i*30,124+offset,25,24,i<view.brightnessPercent/10?from332(0x3A):from332(0x49));
        text(canvas,74,169+offset,"Adjust in 10% steps",.65f,Muted);
        text(canvas,8,194+offset,view.lightFailed?"Light control failed":view.saveFailed?"Save failed":"Automatic save",.55f,view.lightFailed || view.saveFailed?Yellow:Muted);
        hint(canvas,8,219+offset,"`: back    Opt: close");
        controls();pack(rows,wire);return true;
    }
    if(view.identity.page==MenuPage::Confirm) {
        text(canvas,12,60+offset,view.notice,.65f);
        hint(canvas,12,219+offset,view.help);
        controls();pack(rows,wire);return true;
    }
    for(unsigned i=0;i<view.rowCount;++i) {
        const auto& row=view.rows[i];
        listRow(canvas,LocalListTop+LocalListPitch*static_cast<int>(i)+offset,row.label,row.detail,row.selected,row.enabled);
    }
    text(canvas,8,194+offset,view.saveFailed?"Settings save failed; current values applied":view.notice[0]?view.notice:view.help,.50f,
        view.saveFailed || view.notice[0]?Yellow:Muted);
    if (view.total) {
        char position[24]; std::snprintf(position,sizeof position,"%u/%u",view.position+1,view.total);
        canvas.setTextSize(.50f);
        text(canvas,82,219+offset,position,.50f,Muted);
    }
    controls();pack(rows,wire); return true;
}
bool LocalRasterizer::renderHud(const MenuView& view,std::uint32_t elapsed,unsigned top,unsigned rows,
                               std::uint16_t* pixels,std::size_t capacity) {
    if(!view.identity.context.inSession || !validMenu(view) || !pixels || top>=113
        || rows==0 || rows>6 || rows>113-top || capacity<240*rows) return false;
    if(!prepareCanvas()) return false;
    auto& canvas=impl_->canvas; const int offset=-static_cast<int>(top);
    if(view.identity.page==MenuPage::Light) {
        hudRail(canvas,"SCREENS",offset);
        hudTextRow(canvas,0,view.title,.80f,Action,hudScroll(canvas,view.title,elapsed),offset);
        char value[8];std::snprintf(value,sizeof value,"%u%%",view.brightnessPercent);
        hudTextRow(canvas,1,value,.80f,view.saveFailed?Yellow:Ink,0,offset);
        for(unsigned i=0;i<10;++i)canvas.fillRect(38+i*19,52+offset,16,17,i<view.brightnessPercent/10?from332(0x3A):from332(0x49));
        hudTextRow(canvas,3,view.lightFailed?"Light control failed":view.saveFailed?"Save failed":"Automatic save",.65f,view.lightFailed || view.saveFailed?Yellow:Muted,0,offset);
        text(canvas,31,96+offset,", -    / +",.60f,Action);text(canvas,165,96+offset,"esc: back",.55f,from332(0xEC));
        packHud(rows,pixels);
        return true;
    }
    hudRail(canvas,hudRailLabel(view.identity.page),offset);
    if(view.identity.page==MenuPage::Confirm) {
        const bool stop=view.confirmation==LocalAction::StopCodespace;
        hudRow(canvas,0,stop?"Stop Codespace?":"Disconnect?",false,true,0,offset);
        hudDocumentLines(canvas,view.notice,offset);
    } else for(unsigned i=0;i<view.rowCount;++i) {
        const auto& row=view.rows[i]; char line[54]{};
        std::snprintf(line,sizeof line,"%s%s%s",row.label,row.detail[0]?": ":"",row.detail);
        hudRow(canvas,i,line,row.selected,row.enabled,elapsed,offset);
    }
    hudFooter(canvas,view,offset);
    packHud(rows,pixels);
    return true;
}
bool LocalRasterizer::renderHud(const WifiSetupView& view,std::uint32_t elapsed,unsigned top,unsigned rows,
                               std::uint16_t* pixels,std::size_t capacity) {
    if(!view.inSession || !validSetup(view) || !pixels || top>=113 || rows==0 || rows>6
        || rows>113-top || capacity<240*rows || !prepareCanvas()) return false;
    auto& canvas=impl_->canvas; const int offset=-static_cast<int>(top);
    const bool editing=view.page==WifiSetupPage::Name || view.page==WifiSetupPage::Password;
    const bool list=view.page==WifiSetupPage::Networks || view.page==WifiSetupPage::Forget;
    const bool recovery=view.page==WifiSetupPage::ConfirmRecovery;
    const bool confirm=recovery || view.page==WifiSetupPage::ConfirmForget || view.confirmCandidate;
    hudRail(canvas,editing?"ACCESS":confirm?"CONFIRM":view.page==WifiSetupPage::Forget?"FORGET":"WI-FI",offset);
    if(list) {
        for(unsigned i=0;i<view.rowCount;++i) {
            const auto& row=view.rows[i]; char line[54]{};
            std::snprintf(line,sizeof line,"%s%s%s",row.label,row.detail[0]?"  ":"",row.detail);
            hudRow(canvas,i,line,row.selected,true,elapsed,offset);
        }
        MenuView footer; footer.position=view.position; footer.total=view.total;
        footer.saveFailed=view.notice==WifiText::SaveFailed;hudFooter(canvas,footer,offset);
        if(view.page==WifiSetupPage::Networks) text(canvas,119,96+offset,"R",.55f,from332(0xEC));
    } else {
        const auto title=wifiText(view.title);
        hudTextRow(canvas,0,title,recovery?.65f:.80f,Action,recovery?0:hudScroll(canvas,title,elapsed),offset);
        if(editing) {
            hudTextRow(canvas,1,view.label,.80f,Ink,hudScroll(canvas,view.label,elapsed),offset);
            char cursor[66]{}; std::snprintf(cursor,sizeof cursor,"%s_",view.value); const char* tail=cursor;
            canvas.setTextSize(.80f); while(tail[0] && canvas.textWidth(tail)>194) ++tail;
            hudTextRow(canvas,2,tail,.80f,Ink,0,offset);
            hudTextRow(canvas,3,"Enter: continue",.65f,Muted,0,offset);
            text(canvas,31,96+offset,"Values visible",.55f,Muted);
            text(canvas,137,96+offset,"Enter: OK",.55f,Ink);
            text(canvas,210,96+offset,"Opt",.58f,from332(0xEC));
        } else {
            if(recovery) {
                hudTextRow(canvas,1,wifiText(WifiText::DamagedArchive),.65f,Ink,0,offset);
                hudTextRow(canvas,2,view.label,.65f,Ink,hudScroll(canvas,view.label,elapsed,.65f),offset);
                hudTextRow(canvas,3,wifiText(WifiText::OtherArchivesKept),.65f,Ink,0,offset);
            }else hudDocumentLines(canvas,view.page==WifiSetupPage::Scanning?wifiText(WifiText::ScanWait):view.label,offset);
            if(confirm) { MenuView footer; footer.identity.page=MenuPage::Confirm; hudFooter(canvas,footer,offset); }
            else text(canvas,184,96+offset,"Opt: back",.50f,from332(0xEC));
        }
    }
    packHud(rows,pixels);
    return true;
}

bool LocalRasterizer::renderHud(const OperationalHudView& view,std::uint32_t,unsigned top,unsigned rows,
                               std::uint16_t* pixels,std::size_t capacity) {
    const auto& s=view.input;
    if(static_cast<unsigned>(s.mode)>1 || (s.pending|s.held)&~15u || view.zoomPercent>10000 ||
       !pixels || top>=113 || !rows || rows>6 || rows>113-top || capacity<240*rows || !prepareCanvas()) return false;
    auto& c=impl_->canvas;const int offset=-static_cast<int>(top);const auto blue=from332(0x33),orange=from332(0xEC);
    if(view.blank) {
        text(c,6,7+offset,"External display off",.85f,from332(0xF4));
        hudKey(c,Key::Option,6,48,offset,36,24);text(c,53,51+offset,"hold: settings",.75f);
        text(c,6,82+offset,"Screens > TFT light",.75f);
    } else if(s.mode==RemoteMode::Type) {
        hudRail(c,"TYPE",offset,from332(0x2A));
        for(int i=0;i<3;++i) {
            const unsigned b=i==0?1:i==1?2:8;const int x=31+i*52;
            const bool held=(s.held&b)!=0,pending=(s.pending&b)!=0;
            const auto color=held?Ink:pending?Action:Muted;
            text(c,x,1+offset,i==0?"ctrl":i==1?"alt":"Super",.67f,color);
            text(c,x,19+offset,held?"held":pending?"ready":"free",.60f,color);
        }
        hudKey(c,Key::Case,194,0,offset,29,18,s.uppercase || (s.held&4),true);
        text(c,194,19+offset,"Shift",.55f,(s.uppercase || (s.held&4))?blue:Muted);
        if(s.held&4)c.fillRect(229,5+offset,3,9,Ink);else if(s.uppercase)c.fillRect(229,5+offset,3,3,blue);
        c.drawFastHLine(29,33+offset,205,from332(0x49));
        const unsigned mods=s.pending|s.held|(s.uppercase?4:0);
        if(mods&11)hudShortcuts(c,mods,s.fn,offset);
        else if(s.fn) {
            const char* keys[]{"1","2","3","4","5","6","7","8","9","0","-","="};int x=30;
            for(int i=0;i<12;++i) {
                char label[5];std::snprintf(label,sizeof label,"F%d",i+1);c.setTextSize(.50f);const int width=c.textWidth(label);
                text(c,x,35+offset,label,.50f);c.setTextSize(.60f);const int keyWidth=c.textWidth(keys[i]);
                text(c,x+(width-keyWidth)/2,49+offset,keys[i],.60f,orange);c.drawFastVLine(x+width,35+offset,28,from332(0x49));x+=width+1;
            }
            text(c,31,66+offset,"Page up",.55f);text(c,100,66+offset,"[",.60f,orange);
            text(c,139,66+offset,"Page down",.55f);text(c,222,66+offset,"]",.60f,orange);
            const char* letters[]{"H","E","I","P","M"};const char* functions[]{"Home","End","Insert","Print","Menu"};
            for(int i=0;i<5;++i) {const int x=i==4?202:31+i*40;text(c,x,82+offset,functions[i],.55f);text(c,x,96+offset,letters[i],.50f,orange);}
        } else if(mods&4)hudShiftMap(c,offset);
        else {
            c.drawFastHLine(29,74+offset,205,from332(0x49));c.drawFastVLine(132,36+offset,36,from332(0x49));
            text(c,31,38+offset,"Functions",.65f);hudKey(c,Key::Fn,31,54,offset,23,19,false,true);text(c,61,57+offset,"F1-F12",.58f);
            text(c,141,38+offset,"Super",.65f);text(c,141,57+offset,"fn + tab",.58f,orange);
            text(c,31,78+offset,"Stylus",.62f);text(c,31,96+offset,"tap: left",.58f);text(c,139,96+offset,"0.6s: right",.58f);
        }
    } else if(s.window || s.drag) {
        hudRail(c,s.window?"WINDOW":"DRAG",offset,from332(0x69));
        text(c,31,8+offset,s.window?"Move window":"Drag",.88f);
        hudKey(c,Key::Comma,31,42,offset,20,19);hudKey(c,Key::Semicolon,52,42,offset,20,19);hudKey(c,Key::Period,73,42,offset,20,19);hudKey(c,Key::Slash,94,42,offset,20,19);
        hudKey(c,s.window?Key::Enter:Key::Space,30,83,offset,26,23);text(c,59,85+offset,s.window?"place":"release",.71f);
        hudKey(c,Key::Grave,132,83,offset,32,23);text(c,170,85+offset,"cancel",.68f);
    } else {
        hudRail(c,"CONTROL",offset,from332(0x0D));
        c.drawFastVLine(134,2+offset,82,Ink);c.drawFastHLine(29,42+offset,205,Ink);c.drawFastHLine(29,86+offset,205,Ink);
        text(c,31,1+offset,"View",.70f,Action);
        const char* panKeys[]{"E","A","S","D"};
        for(int i=0;i<4;++i) {
            const int x=31+i*26,ax=x+13,ay=26+offset;text(c,x,20+offset,panKeys[i],.75f);
            if(i==0)c.fillTriangle(ax+3,ay,ax,ay+5,ax+6,ay+5,Action);
            if(i==1)c.fillTriangle(ax,ay+3,ax+5,ay,ax+5,ay+6,Action);
            if(i==2)c.fillTriangle(ax,ay,ax+6,ay,ax+3,ay+5,Action);
            if(i==3)c.fillTriangle(ax+5,ay+3,ax,ay,ax,ay+6,Action);
        }
        const unsigned bits[]{1,2,8};const char* labels[]{"Ctrl","Alt","Super"};
        if(!((s.pending|s.held)&11))text(c,140,1+offset,"Pointer",.70f,Yellow);
        else for(int i=0;i<3;++i)if((s.pending|s.held)&bits[i])text(c,140+i*30,2+offset,labels[i],.60f,s.held&bits[i]?Ink:Action);
        hudKey(c,Key::Semicolon,139,20,offset,20,19);hudKey(c,Key::Comma,160,20,offset,20,19);hudKey(c,Key::Period,181,20,offset,20,19);hudKey(c,Key::Slash,202,20,offset,20,19);
        text(c,31,45+offset,"Zoom",.70f,Action);
        if(s.precise)c.fillRect(78,44+offset,54,18,from332(0x0F));
        text(c,80,45+offset,"Aa fine",.60f,s.precise?Ink:blue,s.precise?from332(0x0F):Background);
        hudKey(c,Key::Minus,31,64,offset,21,19);hudKey(c,Key::Equal,54,64,offset,21,19);
        text(c,140,45+offset,"Wheel",.70f,blue);hudKey(c,Key::LeftBracket,139,64,offset,23,19);hudKey(c,Key::RightBracket,164,64,offset,23,19);hudKey(c,Key::Tab,190,64,offset,37,19);
        hudKey(c,Key::Enter,29,90,offset,24,21);text(c,55,92+offset,"click",.68f);hudKey(c,Key::Space,88,90,offset,22,21);text(c,113,92+offset,"drag",.68f);text(c,154,92+offset,"F window",.67f);
        char zoom[10];if(view.zoomPercent)std::snprintf(zoom,sizeof zoom,"%u%%",view.zoomPercent);else std::strcpy(zoom,"--");text(c,80,64+offset,zoom,.70f);
    }
    packHud(rows,pixels);
    return true;
}
bool LocalRasterizer::renderHud(const HomeView& view,std::uint32_t,unsigned top,unsigned rows,std::uint16_t* pixels,std::size_t capacity) {
    if(!pixels || top>=113 || !rows || rows>6 || rows>113-top || capacity<240*rows ||
       !std::memchr(view.notice,'\0',sizeof view.notice) || !prepareCanvas())return false;
    auto& c=impl_->canvas;const int offset=-int(top);
    text(c,8,5+offset,"CS OS",.85f,Action);
    text(c,8,31+offset,"Controls on TFT",.75f);
    const auto network=view.phase==HomePhase::ChangingNetwork?"Wi-Fi: connecting":
        view.phase==HomePhase::RestoringNetwork?"Wi-Fi: restoring":view.online?"Wi-Fi: connected":"Wi-Fi: offline";
    text(c,8,57+offset,network,.70f,view.online?Ink:Yellow);
    char status[64];std::snprintf(status,sizeof status,"Codespace: %s",homeText(homeHostText(view)));
    const auto* detail=view.notice[0]?view.notice:status;
    c.setClipRect(8,84+offset,224,25);text(c,8,84+offset,detail,.65f,Muted);c.clearClipRect();
    packHud(rows,pixels);return true;
}
bool LocalRasterizer::renderHudStatus(const HudStatusView& view,unsigned top,unsigned rows,std::uint16_t* pixels,std::size_t capacity) {
    if(view.batteryPercent < -1 || view.batteryPercent>100 || view.cpuPercent < -1 || view.cpuPercent>100 ||
       view.rssi < -128 || view.rssi>0 || !pixels || top<113 || top>=135 || !rows || rows>6 || rows>135-top || capacity<240*rows || !prepareCanvas()) return false;
    auto& c=impl_->canvas;const int offset=-static_cast<int>(top);const auto bg=from332(0x25),orange=from332(0xEC),blue=from332(0x33);
    c.fillRect(0,113+offset,240,22,bg);
    const auto latch=[&](int x,const char* name,bool enabled,std::uint16_t face,std::uint16_t color) {
        if(enabled)c.fillRect(x-2,114+offset,24,19,face);
        text(c,x,118+offset,name,.66f,enabled?Ink:color,enabled?face:bg);
    };
    latch(5,"fn",view.input.fn,from332(0xC4),orange);
    latch(28,"Aa",view.editor?view.input.uppercase:view.input.mode==RemoteMode::Type?
        view.input.uppercase || (view.input.held&4):view.input.precise,from332(0x0F),blue);
    const int bars=!view.online?0:view.rssi>-60?3:view.rssi>-75?2:1;
    for(int i=0;i<3;++i) {const int h=6+4*i;c.fillRect(53+i*6,130-h+offset,3,h,i<bars?from332(0x3A):Ink);}
    if(!view.online)c.drawLine(52,116+offset,69,129+offset,from332(0xF2));
    c.fillTriangle(78,116+offset,71,125+offset,76,125+offset,Yellow);c.fillTriangle(74,129+offset,82,120+offset,77,120+offset,Yellow);
    const auto chip=from332(0xB7);c.fillRect(129,117+offset,11,13,chip);c.fillRect(131,119+offset,7,9,bg);
    for(int i=0;i<3;++i){c.fillRect(127,119+i*4+offset,2,1,chip);c.fillRect(140,119+i*4+offset,2,1,chip);}
    const auto percent=[&](int x,int value) {
        char digits[12];if(value<0)std::strcpy(digits,"--");else std::snprintf(digits,sizeof digits,"%d",value);
        text(c,x,115+offset,digits,value==100?.67f:.78f,Ink,bg);
        text(c,x+c.textWidth(digits)+1,120+offset,"%",.46f,Ink,bg);
    };
    percent(85,view.batteryPercent);percent(145,view.cpuPercent);
    char fps[16];if(view.microphoneActive)std::strcpy(fps,"MIC ON");else if(view.ready)std::snprintf(fps,sizeof fps,"%u FPS",view.fps);else std::strcpy(fps,"- FPS");
    const float size=view.microphoneActive || std::strlen(fps)>6?.59f:.72f;c.setTextSize(size);
    text(c,239-c.textWidth(fps),117+offset,fps,size,view.ready?Ink:from332(0xF2),bg);
    packHud(rows,pixels);
    return true;
}
} // namespace csos
