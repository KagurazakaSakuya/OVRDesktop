#pragma once
#include "HandPointers.h"
#include "NotificationPanel.h"
#include "Keyboard.h"
#include "SettingsPanel.h"
#include "DesktopStatusPanel.h"

inline void verifyOverlayPlacementCache() {
    OverlayPlacementCache state; desktop::Transform pose;
    if(!state.needsPosition(pose,false) || !state.needsWidth(1.2f)) throw std::runtime_error("Overlay cache skipped initial placement");
    state.rememberPosition(pose,false); state.rememberWidth(1.2f);
    // Hiding/showing does not change OpenVR's retained transform or size.
    for(int frame=0;frame<10000;++frame)
        if(state.needsPosition(pose,false) || state.needsWidth(1.2f)) throw std::runtime_error("Overlay cache resubmitted unchanged state");
    auto tiny=pose; tiny.m[0][3]=std::nextafter(0.f,1.f);
    if(!state.needsPosition(tiny,false) || !state.needsWidth(std::nextafter(1.2f,2.f)))
        throw std::runtime_error("Overlay cache discarded a real movement or scale change");
    if(!state.needsPosition(pose,true)) throw std::runtime_error("Overlay cache ignored HUD activation");
    state.rememberPosition(pose,true);
    if(state.needsPosition(pose,true) || !state.needsPosition(pose,false)) throw std::runtime_error("Overlay cache ignored HUD deactivation");
    state.invalidate();
    if(!state.needsPosition(pose,true) || !state.needsWidth(1.2f)) throw std::runtime_error("Overlay cache did not invalidate");
}

inline void benchmarkPanelRepaints() {
    constexpr int frames=400;
    desktop::KeyboardLayout layout; desktop::KeyboardModifiers mods;
    auto benchmark=[&](bool full) {
        KeyboardCanvas canvas; std::uint64_t bytes=0;
        auto start=std::chrono::steady_clock::now();
        for(int frame=0;frame<frames;++frame) {
            if(full) canvas.invalidate();
            canvas.draw(layout,mods,frame%int(layout.keys().size()));
            canvas.rgba();
            for(const auto& rect:canvas.dirtyRegions()) bytes+=std::uint64_t(rect.right-rect.left)*(rect.bottom-rect.top)*4;
        }
        double elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        return std::pair{elapsed,bytes};
    };
    auto reference=benchmark(true),incremental=benchmark(false);
    if(incremental.second>=reference.second/4) throw std::runtime_error("Hover redraw no longer limits changed pixel area");
    std::cout << "Keyboard hover CPU (" << frames << " frames, same pixels): full=" << reference.first << " ms, incremental="
        << incremental.first << " ms; upload bytes=" << reference.second << " -> " << incremental.second << '\n';
}

// Offline GPU regression: no compositor or real keyboard/mouse input required.
inline int verifyPanelTextures(ID3D11Device* device) {
    verifyOverlayPlacementCache();
    // Exercise the same deferred canvas/texture path used by closed VR panels,
    // including changing language before opening and retaining the first image.
    DeferredPanelCanvas<SettingsCanvas> unopened;
    PanelTexture deferredTexture(device,SettingsCanvas::Width,SettingsCanvas::Height);
    unopened.setLanguage(desktop::i18n::Language::Japanese);
    if(unopened.allocated() || deferredTexture.allocated()) throw std::runtime_error("Closed panel allocated image resources");
    auto& firstCanvas=unopened.get();
    Settings deferredSettings; firstCanvas.draw(deferredSettings,{0,0,2560,1440},-1);
    SettingsCanvas expectedDeferred(desktop::i18n::Language::Japanese);
    expectedDeferred.draw(deferredSettings,{0,0,2560,1440},-1);
    if(firstCanvas.rgba()!=expectedDeferred.rgba()) throw std::runtime_error("Deferred panel used stale language or pixels");
    deferredTexture.upload(firstCanvas.rgba(),firstCanvas.dirtyRegions());
    if(!deferredTexture.allocated() || &unopened.get()!=&firstCanvas) throw std::runtime_error("Opened panel did not retain its resources");
    ComPtr<ID3D11DeviceContext> context; device->GetImmediateContext(&context);
    int uploads=0;
    auto verify=[&](PanelTexture& texture,const std::vector<unsigned char>& pixels,const std::vector<RECT>* regions=nullptr) {
        auto* original=texture.texture();
        ComPtr<IDXGIResource> resource; check(original->QueryInterface(IID_PPV_ARGS(&resource)),"Query shared panel resource");
        HANDLE shared=nullptr; check(resource->GetSharedHandle(&shared),"Get compositor share handle");
        if(!shared) throw std::runtime_error("Panel texture cannot be shared with the compositor");
        if(regions) texture.upload(pixels,*regions); else texture.upload(pixels);
        if(texture.texture()!=original) throw std::runtime_error("Panel redraw replaced its texture");
        D3D11_TEXTURE2D_DESC desc{}; original->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.MiscFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        check(device->CreateTexture2D(&desc,nullptr,&staging),"Create panel readback texture");
        context->CopyResource(staging.Get(),original);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Map panel readback");
        bool matches=true;
        for(UINT y=0;y<desc.Height;++y)
            if(std::memcmp(static_cast<const unsigned char*>(mapped.pData)+size_t(y)*mapped.RowPitch,
                pixels.data()+size_t(y)*desc.Width*4,size_t(desc.Width)*4)!=0) matches=false;
        context->Unmap(staging.Get(),0);
        if(!matches) throw std::runtime_error("Panel pixels corrupted during hover redraw");
        ++uploads;
    };
    ToolbarCanvas toolbar;
    PanelTexture barTexture(device,ToolbarCanvas::Width,ToolbarCanvas::Height);
    for(int round=0;round<3;++round) for(int hover=-1;hover<=desktop::ToolbarLayout::ToggleIndex;++hover) {
        toolbar.draw(round==1,true,6,hover,round==2,-1,{},false,round==1); verify(barTexture,toolbar.rgba());
    }
    KeyboardCanvas keyboard; desktop::KeyboardLayout layout; desktop::KeyboardModifiers mods;
    PanelTexture keyTexture(device,KeyboardCanvas::Width,KeyboardCanvas::Height);
    for(int hover=-1;hover<int(layout.keys().size());++hover) {
        mods.shift=hover%2==0; mods.control=hover%3==0;
        keyboard.draw(layout,mods,hover); verify(keyTexture,keyboard.rgba());
    }
    // Check the entire resulting texture, including alpha and untouched pixels,
    // against a full repaint after every partial key/button hover update.
    ToolbarCanvas referenceBar;
    for(int round=0;round<3;++round) for(int hover=-1;hover<=desktop::ToolbarLayout::ToggleIndex;++hover) {
        bool touch=round==1,pinned=round==2,hud=round!=0;
        toolbar.draw(touch,true,8,hover,pinned,-1,{},false,hud);
        referenceBar.invalidate(); referenceBar.draw(touch,true,8,hover,pinned,-1,{},false,hud);
        if(toolbar.rgba()!=referenceBar.rgba()) throw std::runtime_error("Incremental toolbar redraw changed pixels");
        verify(barTexture,toolbar.rgba(),&toolbar.dirtyRegions());
    }
    KeyboardCanvas referenceKey;
    for(int round=0;round<3;++round) for(int hover=-1;hover<int(layout.keys().size());++hover) {
        mods.shift=round==1; mods.caps=round==2; mods.control=round==1; mods.alt=round==2; mods.win=round==1;
        bool blocked=round==2;
        keyboard.draw(layout,mods,hover,blocked);
        referenceKey.invalidate(); referenceKey.draw(layout,mods,hover,blocked);
        if(keyboard.rgba()!=referenceKey.rgba()) throw std::runtime_error("Incremental keyboard redraw changed pixels");
        verify(keyTexture,keyboard.rgba(),&keyboard.dirtyRegions());
    }
    const std::array<std::array<int,2>,8> dualHovers{{
        {{0,1}},{{1,0}},{{0,0}},{{2,1}},{{-1,1}},{{1,-1}},{{-1,-1}},{{3,4}}
    }};
    for(int round=0;round<3;++round) for(const auto& hovers:dualHovers) {
        mods.shift=round==1; mods.control=round==2;
        keyboard.draw(layout,mods,hovers,round==2);
        referenceKey.invalidate(); referenceKey.draw(layout,mods,hovers,round==2);
        if(keyboard.rgba()!=referenceKey.rgba()) throw std::runtime_error("Dual-hand keyboard hover left stale pixels");
        verify(keyTexture,keyboard.rgba(),&keyboard.dirtyRegions());
    }
    const auto lock=std::find_if(layout.keys().begin(),layout.keys().end(),[](const auto& key) { return key.kind==desktop::KeyKind::Lock; });
    if(lock==layout.keys().end()) throw std::runtime_error("Keyboard lock key missing");
    const int lockKey=int(lock-layout.keys().begin());
    mods={true,false,true,true,true};
    keyboard.draw(layout,mods,-1,false,{},false); const auto unlockedPixels=keyboard.rgba();
    keyboard.draw(layout,mods,-1,false,{},true);
    if(keyboard.rgba()==unlockedPixels) throw std::runtime_error("Keyboard lock has no visual feedback");
    verify(keyTexture,keyboard.rgba(),&keyboard.dirtyRegions());
    for(bool locked:{true,false,true}) for(int hover:{lockKey,-1,0}) {
        keyboard.draw(layout,mods,hover,false,{},locked);
        referenceKey.invalidate(); referenceKey.draw(layout,mods,hover,false,{},locked);
        if(keyboard.rgba()!=referenceKey.rgba()) throw std::runtime_error("Keyboard lock/hover redraw changed pixels");
        verify(keyTexture,keyboard.rgba(),&keyboard.dirtyRegions());
    }
    for(bool expanded:{false,true,false,true}) {
        layout.setExpanded(expanded);
        keyboard.draw(layout,mods,-1,false,{},false);
        referenceKey.invalidate(); referenceKey.draw(layout,mods,-1,false,{},false);
        if(keyboard.rgba()!=referenceKey.rgba()) throw std::runtime_error("Keyboard function area retained stale expanded/collapsed pixels");
        verify(keyTexture,keyboard.rgba(),&keyboard.dirtyRegions());
        keyboard.draw(layout,mods,-1,false,{},false);
        if(!keyboard.dirtyRegions().empty()) throw std::runtime_error("Unchanged keyboard function area repeated a texture upload");
    }
    for(const auto& held:std::array<std::array<WORD,2>,6>{{
        {{VK_BACK,0}},{{VK_BACK,VK_BACK}},{{VK_BACK,VK_LEFT}},{{0,VK_LEFT}},{{0,0}},{{'A','B'}}}}) {
        keyboard.draw(layout,mods,std::array<int,2>{{-1,-1}},false,{},false,held);
        referenceKey.invalidate(); referenceKey.draw(layout,mods,std::array<int,2>{{-1,-1}},false,{},false,held);
        if(keyboard.rgba()!=referenceKey.rgba()) throw std::runtime_error("Keyboard held-key feedback retained stale pressed pixels");
        verify(keyTexture,keyboard.rgba(),&keyboard.dirtyRegions());
        keyboard.draw(layout,mods,std::array<int,2>{{-1,-1}},false,{},false,held);
        if(!keyboard.dirtyRegions().empty()) throw std::runtime_error("Unchanged held keyboard key repeated a texture upload");
    }
    // Regression for a pointer moving inside one button, where hover does not
    // change, and across caption/margin areas with no clickable button at all.
    auto verifyPointer=[&](auto& canvas,PanelTexture& texture,int width,int height,auto draw) {
        draw(PanelPointer{}); auto background=canvas.rgba();
        std::vector<PanelPointer> trace{{30,30,false},{60,30,false},{60,30,true},
            {width/2,height-8,false},{0,0,false},{width-1,height-1,false}};
        std::vector<unsigned char> previous;
        for(const auto& pointer:trace) {
            draw(pointer); auto pixels=canvas.rgba();
            bool changed=false;
            for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
                size_t offset=(size_t(y)*width+x)*4;
                if(std::memcmp(pixels.data()+offset,background.data()+offset,4)==0) continue;
                changed=true;
                if(std::abs(x-pointer.x)>12 || std::abs(y-pointer.y)>12)
                    throw std::runtime_error("Panel pointer left a trail outside its current position");
            }
            if(!changed) throw std::runtime_error("Panel pointer missing from rendered pixels");
            if(pointer.down && pixels==previous) throw std::runtime_error("Pointer press feedback missing");
            verify(texture,pixels); previous=std::move(pixels);
        }
        draw(PanelPointer{}); auto cleared=canvas.rgba();
        if(cleared!=background) throw std::runtime_error("Panel pointer remained after leaving the panel");
        verify(texture,cleared);
    };
    verifyPointer(toolbar,barTexture,ToolbarCanvas::Width,ToolbarCanvas::Height,[&](const PanelPointer& pointer) {
        toolbar.draw(false,true,6,-1,false,0,pointer);
    });
    verifyPointer(keyboard,keyTexture,KeyboardCanvas::Width,KeyboardCanvas::Height,[&](const PanelPointer& pointer) {
        keyboard.draw(layout,mods,-1,false,pointer);
    });
    toolbar.draw(true,true,8,desktop::ToolbarLayout::ToggleIndex,true,-1,{},true); verify(barTexture,toolbar.rgba());
    PanelTexture miniTexture(device,desktop::ToolbarLayout::ToggleWidth,ToolbarCanvas::Height);
    verify(miniTexture,collapsedToolbarPixels(toolbar.rgba()));
    PanelTexture pointerTexture(device,40,40);
    auto left=handPointerPixels(0,false),right=handPointerPixels(1,false);
    if(left==right || left[3]!=0) throw std::runtime_error("Dual pointer color/transparency regression");
    for(int hand=0;hand<2;++hand) for(bool pressed:{false,true}) verify(pointerTexture,handPointerPixels(hand,pressed));
    NotificationCanvas toast; PanelTexture toastTexture(device,NotificationCanvas::Width,NotificationCanvas::Height);
    for(const auto& body:{L"通知正文",L"Long notification body with text wrapping, symbols A&B, and 中文内容。\nSecond line of notification content."}) {
        toast.draw({1,0,L"示例应用",body}); verify(toastTexture,toast.rgba());
    }
    DesktopStatusCanvas status,referenceStatus;
    PanelTexture statusTexture(device,DesktopStatusCanvas::Width,DesktopStatusCanvas::Height);
    for(const auto& snapshot:std::array<desktop::DesktopStatusSnapshot,6>{{
        {L"08:09",72},{L"08:10",72},{L"08:10",0},{L"08:10",std::nullopt},{L"23:59",15},{L"00:00",100}}}) {
        status.draw(snapshot); referenceStatus.invalidate(); referenceStatus.draw(snapshot);
        if(status.rgba()!=referenceStatus.rgba()) throw std::runtime_error("Desktop status update retained stale clock or battery pixels");
        if(std::any_of(status.rgba().begin(),status.rgba().begin()+4,[](unsigned char value) { return value!=0; }))
            throw std::runtime_error("Desktop status background must remain fully transparent");
        verify(statusTexture,status.rgba(),&status.dirtyRegions());
        if(status.draw(snapshot) || !status.dirtyRegions().empty()) throw std::runtime_error("Unchanged desktop status repeated a texture upload");
    }
    // Exercise every built-in language, including long labels and locked/held states.
    PanelTexture settingsTexture(device,SettingsCanvas::Width,SettingsCanvas::Height);
    SettingsCanvas changingSettings,referenceSettings;
    Settings changing;
    desktop::Rect changingSource{0,0,2560,1440};
    for(int step=0;step<10;++step) {
        switch(step) {
        case 1: changing.stabilization=false; break;
        case 2: changing.deadzonePx=40; break;
        case 3: changing.smoothingMs=100; break;
        case 4: changing.resolutionHeight=720; break;
        case 5: changing.fps=144; break;
        case 6: changing.scale=2; break;
        case 7: changingSource.width=1920; break;
        case 8: changingSource.height=1080; break;
        case 9: changing.resolutionHeight=0; break;
        }
        changingSettings.draw(changing,changingSource,0);
        referenceSettings.invalidate(); referenceSettings.draw(changing,changingSource,0);
        if(changingSettings.rgba()!=referenceSettings.rgba()) throw std::runtime_error("Settings fast path skipped a changed display value");
        verify(settingsTexture,changingSettings.rgba(),&changingSettings.dirtyRegions());
        changingSettings.draw(changing,changingSource,0);
        if(!changingSettings.dirtyRegions().empty()) throw std::runtime_error("Unchanged settings repeated a texture upload");
    }
    changing.fps=0;
    for(const auto detected:std::array<float,5>{0.f,90.f,120.f,119.88f,0.f}) {
        changing.headsetRefreshHz=detected;
        changingSettings.draw(changing,changingSource,0);
        referenceSettings.invalidate(); referenceSettings.draw(changing,changingSource,0);
        if(changingSettings.dirtyRegions().empty() || changingSettings.rgba()!=referenceSettings.rgba())
            throw std::runtime_error("Settings cache skipped an automatic headset refresh change");
        verify(settingsTexture,changingSettings.rgba(),&changingSettings.dirtyRegions());
        changingSettings.draw(changing,changingSource,0);
        if(!changingSettings.dirtyRegions().empty()) throw std::runtime_error("Unchanged automatic refresh repeated a texture upload");
    }
    changing.fps=90;
    changingSettings.draw(changing,changingSource,0);
    changing.headsetRefreshHz=120;
    changingSettings.draw(changing,changingSource,0);
    if(!changingSettings.dirtyRegions().empty()) throw std::runtime_error("Manual refresh repaint follows an unrelated headset update");
    for(size_t i=0;i<size_t(desktop::i18n::Language::Count);++i) {
        auto lang=desktop::i18n::Language(i);
        ToolbarCanvas localizedBar(lang); KeyboardCanvas localizedKeys(lang);
        desktop::KeyboardLayout localizedLayout(lang);
        localizedBar.draw(true,true,40,-1,true,-1,{},false,true); verify(barTexture,localizedBar.rgba());
        localizedBar.draw(false,false,0,-1); verify(barTexture,localizedBar.rgba());
        localizedBar.draw(false,false,0,-1,false,-1,{},false,false,true,false); verify(barTexture,localizedBar.rgba());
        SettingsCanvas options(lang),reference(lang); Settings settings;
        for(int hover=-1;hover<=desktop::SettingsLayout::Close;++hover) {
            options.draw(settings,{0,0,2560,1440},hover); reference.invalidate(); reference.draw(settings,{0,0,2560,1440},hover);
            if(options.rgba()!=reference.rgba()) throw std::runtime_error("Incremental settings redraw changed pixels");
            verify(settingsTexture,options.rgba(),&options.dirtyRegions());
        }
        options.draw(settings,{0,0,2560,1440},desktop::SettingsLayout::Close);
        if(!options.dirtyRegions().empty()) throw std::runtime_error("Unchanged settings panel repainted");
        settings.scale=2; settings.resolutionHeight=2160; settings.stabilization=false; settings.fps=144;
        options.draw(settings,{0,0,1920,1080},0); verify(settingsTexture,options.rgba(),&options.dirtyRegions());
        desktop::KeyboardModifiers held; held.shift=true; held.control=true; held.alt=true; held.win=true;
        localizedKeys.draw(localizedLayout,held,-1,false,{},true); verify(keyTexture,localizedKeys.rgba());
        localizedKeys.draw(localizedLayout,{},-1,true); verify(keyTexture,localizedKeys.rgba());
    }
    // Reuse existing canvases while switching language. Their first repaint
    // must match a fresh localized canvas, including unchanged hover/state.
    ToolbarCanvas switchingBar(desktop::i18n::Language::English);
    KeyboardCanvas switchingKeys(desktop::i18n::Language::English);
    SettingsCanvas switchingSettings(desktop::i18n::Language::English);
    NotificationCanvas switchingNotification(desktop::i18n::Language::English);
    for(size_t i=0;i<size_t(desktop::i18n::Language::Count);++i) {
        const auto language=desktop::i18n::Language(i);
        ToolbarCanvas expectedBar(language); KeyboardCanvas expectedKeys(language); SettingsCanvas expectedSettings(language);
        NotificationCanvas expectedNotification(language);
        desktop::KeyboardLayout translated(language); desktop::KeyboardModifiers held{true,false,true,true,true}; Settings preferences;
        switchingBar.setLanguage(language); switchingKeys.setLanguage(language); switchingSettings.setLanguage(language);
        switchingNotification.setLanguage(language);
        switchingBar.draw(true,true,6,-1,true,-1,{},false,true);
        expectedBar.draw(true,true,6,-1,true,-1,{},false,true);
        switchingKeys.draw(translated,held,-1,false,{},true); expectedKeys.draw(translated,held,-1,false,{},true);
        switchingSettings.draw(preferences,{0,0,1920,1080},-1); expectedSettings.draw(preferences,{0,0,1920,1080},-1);
        const desktop::NotificationText notice{1,0,L"",L"Language change test"};
        switchingNotification.draw(notice); expectedNotification.draw(notice);
        if(switchingBar.rgba()!=expectedBar.rgba() || switchingKeys.rgba()!=expectedKeys.rgba() || switchingSettings.rgba()!=expectedSettings.rgba() ||
           switchingNotification.rgba()!=expectedNotification.rgba())
            throw std::runtime_error("Live language switch did not replace all localized pixels");
        verify(barTexture,switchingBar.rgba(),&switchingBar.dirtyRegions());
        verify(keyTexture,switchingKeys.rgba(),&switchingKeys.dirtyRegions());
        verify(settingsTexture,switchingSettings.rgba(),&switchingSettings.dirtyRegions());
        verify(toastTexture,switchingNotification.rgba());
        switchingBar.setLanguage(language); switchingKeys.setLanguage(language); switchingSettings.setLanguage(language);
        switchingBar.draw(true,true,6,-1,true,-1,{},false,true);
        switchingKeys.draw(translated,held,-1,false,{},true);
        switchingSettings.draw(preferences,{0,0,1920,1080},-1);
        if(!switchingBar.dirtyRegions().empty() || !switchingKeys.dirtyRegions().empty() || !switchingSettings.dirtyRegions().empty())
            throw std::runtime_error("Unchanged language caused continuous panel redraws");
    }
    benchmarkPanelRepaints();
    return uploads;
}
