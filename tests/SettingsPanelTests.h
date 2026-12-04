#pragma once
#include "../src/SettingsPanel.h"
inline void testSettingsPanel() {
    using namespace desktop;
    Settings settings;
    auto native=settings.renderSize(2560,1440);
    expectNear(native.x,2560,"native quality preserves desktop width"); expectNear(native.y,1440,"native quality preserves desktop height");
    settings.resolutionHeight=720; settings.scale=1.5f;
    auto scaled=settings.renderSize(2560,1440);
    expectNear(scaled.x,1920,"base resolution and supersampling compose with original aspect"); expectNear(scaled.y,1080,"supersampling scales the chosen resolution");
    auto portrait=settings.renderSize(1080,1920);
    expectNear(portrait.x,608,"portrait aspect uses rounded output width"); expectNear(portrait.y,1080,"portrait chosen vertical resolution");
    settings.resolutionHeight=4320; settings.scale=2;
    auto wide=settings.renderSize(7680,2160);
    require(wide.x==8192 && wide.y==2304,"texture limit preserves ultrawide aspect");
    settings={}; settings.scale=1.37f;
    adjustSettings(settings,10); expectNear(settings.scale,1.5f,"custom scale advances to next preset");
    adjustSettings(settings,9); expectNear(settings.scale,1.25f,"render scale moves down without cycling");
    settings.scale=2; adjustSettings(settings,10); expectNear(settings.scale,2,"supersampling upper bound");
    settings.fps=61; adjustSettings(settings,8); require(settings.fps==72,"custom refresh rate advances to next supported preset");
    settings.deadzonePx=40; adjustSettings(settings,2); expectNear(settings.deadzonePx,40,"radius upper bound");
    settings.smoothingMs=0; adjustSettings(settings,3); expectNear(settings.smoothingMs,0,"smoothing lower bound");
    bool before=settings.stabilization; adjustSettings(settings,0); require(settings.stabilization!=before,"settings toggles stabilization");
    for(int id=0;id<=SettingsLayout::Close;++id) {
        auto r=SettingsLayout::box(id);
        require(SettingsLayout::hit({float(r.left+r.right)*.5f/SettingsLayout::Width,float(r.top+r.bottom)*.5f/SettingsLayout::Height})==id,"settings action is inside its displayed target");
    }
    require(SettingsLayout::hit({.5f,.95f})==-1,"output summary cannot be clicked through as a control");
    require(SettingsLayout::hit({-1,.5f})==-1,"settings rejects off-panel coordinates");
    Transform screen; screen.m[2][3]=-2;
    std::array<InputSurface,4> surfaces{{{screen,1.6f,.9f},{ToolbarLayout::pose(screen,1.6f,.9f,false),1.6f,ToolbarLayout::height(1.6f)},
        {screen,1.2f,.6f,false},{SettingsLayout::pose(screen),SettingsLayout::width(1.6f),SettingsLayout::height(1.6f),true}}};
    require(nearestSurface(Transform{},surfaces).surface==3,"settings in front prevents desktop click-through");
    surfaces[3].visible=false;
    for(bool enabled:{false,true}) {
        surfaces[0].visible=pointerSurfaceEnabled(0,enabled); surfaces[2].visible=pointerSurfaceEnabled(2,enabled);
        // Place keyboard off the desktop ray for this routing check.
        surfaces[2].pose.m[0][3]=5;
        require(capturesController(true,Transform{},surfaces)==enabled,"disabled desktop returns controller input to the game");
        require(pointerSurfaceEnabled(1,enabled) && pointerSurfaceEnabled(3,enabled),"controls always allow restoring a disabled pointer");
    }
    ClickLatch click;
    click.update(true,false); require(click.update(true,true)==ClickLatch::Edge::Down,"new settings press");
    click.update(false,true);
    require(click.update(true,true)==ClickLatch::Edge::None,"resuming pointing never replays a held trigger");
    click.update(true,false); require(click.update(true,true)==ClickLatch::Edge::Down,"fresh press works after restoration");
    auto path=std::filesystem::temp_directory_path()/(L"ovr-settings-panel-"+std::to_wstring(GetCurrentProcessId())+L".ini");
    { std::ofstream out(path); out << "[input]\nadministrator_helper=1\n[screen]\nwidth_m=2.3\n[capture]\nmonitor=1\n"; }
    settings.resolutionHeight=1440; settings.scale=1.75f; settings.fps=90; settings.smoothingMs=32; settings.deadzonePx=16; settings.notifications=false;
    require(settings.savePanel(path),"save all panel preferences");
    auto restored=Settings::load(path);
    require(restored.resolutionHeight==1440 && restored.fps==90 && restored.monitor==1,"resolution and rate restore without losing monitor");
    expectNear(restored.scale,1.75f,"render scale restored"); expectNear(restored.smoothingMs,32,"smoothing restored"); expectNear(restored.deadzonePx,16,"radius restored");
    expectNear(restored.width,2.3f,"capture quality does not change physical screen size");
    require(GetPrivateProfileIntW(L"input",L"administrator_helper",0,path.c_str())==1,"settings preserves administrator permission preference");
    require(!restored.notifications,"notification disable survives restart without changing capture preferences");
    settings.notifications=true;
    require(settings.savePanel(path) && Settings::load(path).notifications,"notification re-enable persists without requiring a script");
    std::filesystem::remove(path);
}
