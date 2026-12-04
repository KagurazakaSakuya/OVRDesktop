#pragma once
#include "../src/MouseInput.h"
#include "../src/KeyboardInput.h"

void testPhysicalInputReleases() {
    std::array<bool,256> physical{};
    auto held=[&](unsigned key) { return key<physical.size() && physical[key]; };
    std::vector<INPUT> sent;
    auto send=[&](UINT count,INPUT* inputs,int size)->UINT {
        require(size==sizeof(INPUT),"release test uses valid Windows input records");
        sent.insert(sent.end(),inputs,inputs+count); return count;
    };
    MouseExitState mouseExit;
    MouseInput mouse(nullptr,&mouseExit,held,send);
    mouse.buttons(true,false,false);
    mouse.buttons(true,true,true);
    require(sent.size()==2 && !mouse.inputReleased(),"VR drag owns both successfully pressed buttons");
    physical[VK_LBUTTON]=true;
    sent.clear(); mouse.release();
    require(sent.size()==1 && sent[0].mi.dwFlags==MOUSEEVENTF_RIGHTUP,"handover releases only the button not physically held");
    require(mouseExit.pendingUps.load()==MOUSEEVENTF_LEFTUP && !mouse.inputReleased(),"physical drag retains deferred release ownership");
    sent.clear();
    for(int i=0;i<100;++i) mouse.release();
    require(sent.empty() && !mouse.takeLeftClick(),"paused polling cannot interrupt a held drag or create a completed click");
    physical[VK_LBUTTON]=false; mouse.release();
    require(sent.size()==1 && sent[0].mi.dwFlags==MOUSEEVENTF_LEFTUP,"physical release permits the pending VR up");
    require(mouse.inputReleased() && mouseExit.pendingUps.load()==0,"mouse cleanup completes before controller resumes");
    sent.clear(); mouse.buttons(true,true,false);
    require(sent.empty(),"held trigger at re-entry cannot create a new click");
    mouse.buttons(true,false,false); mouse.buttons(true,true,false);
    require(sent.size()==1 && sent[0].mi.dwFlags==MOUSEEVENTF_LEFTDOWN,"fresh trigger after neutral can own a new drag");
    mouse.release();

    KeyboardExitState keyboardExit;
    KeyboardSender keyboard(keyboardExit,send,held);
    require(keyboard.send({virtualKeyEvent(VK_LCONTROL),virtualKeyEvent(VK_LSHIFT)}),"seed VR sticky modifiers");
    physical[VK_LCONTROL]=true;
    sent.clear();
    require(!keyboard.release(),"physical Ctrl defers its matching VR release");
    require(sent.size()==1 && sent[0].ki.wVk==VK_LSHIFT && (sent[0].ki.dwFlags&KEYEVENTF_KEYUP),"unrelated VR Shift is released immediately");
    require(keyboard.holds(VK_LCONTROL) && keyboardExit.releases().size()==1,"deferred Ctrl remains tracked for retry");
    sent.clear();
    for(int i=0;i<100;++i) keyboard.retryRelease();
    require(sent.empty(),"retrying a physically held modifier sends no up events");
    require(!keyboard.send({virtualKeyEvent('C')}) && sent.empty(),"new VR typing cannot precede pending cleanup");
    physical[VK_LCONTROL]=false; keyboard.retryRelease();
    require(sent.size()==1 && sent[0].ki.wVk==VK_LCONTROL && (sent[0].ki.dwFlags&KEYEVENTF_KEYUP),"physical Ctrl release allows deferred cleanup");
    require(keyboard.empty() && keyboardExit.releases().empty(),"keyboard and watchdog have no stale holds after handover");
    sent.clear();
    require(keyboard.send({virtualKeyEvent('C'),virtualKeyEvent('C',true)}) && sent.size()==2,"VR typing works again after physical priority ends");

    for(WORD modifier:{WORD(VK_LCONTROL),WORD(VK_LSHIFT),WORD(VK_LMENU),WORD(VK_LWIN)}) {
        require(keyboard.send({virtualKeyEvent(modifier)}),"latch modifier before a physical user presses the same key");
        physical[modifier]=true;
        sent.clear();
        const std::vector<INPUT> unlock{virtualKeyEvent(modifier,true)};
        require(physicalKeyboardModifiersHeld(keyboard),"a real modifier is recognized even when VR also owns that modifier");
        require(keyboard.blockedByPhysicalInput(unlock) && !keyboard.send(unlock),"manual sticky unlock cannot release the matching physical modifier");
        require(keyboard.lastSendBlockedByPhysicalInput(),"physical collision is distinguishable from a target permission failure");
        require(sent.empty() && keyboard.holds(modifier) && keyboardExit.releases().size()==1,"blocked unlock changes neither Windows input nor injected ownership");
        physical[modifier]=false;
        require(!keyboard.blockedByPhysicalInput(unlock) && keyboard.send(unlock),"manual unlock works once the physical modifier is released");
        require(!keyboard.lastSendBlockedByPhysicalInput(),"successful input clears the physical refusal reason");
        require(keyboard.empty() && keyboardExit.releases().empty(),"manual unlock cleans ownership after physical release");
    }
    desktop::KeyboardModifiers winLatched; winLatched.win=true;
    require(keyboard.send({virtualKeyEvent(VK_LWIN)}),"latch Win before clipboard collision");
    physical[VK_LWIN]=true; sent.clear();
    desktop::KeyboardKey copy{{},L"Copy",L"Copy",0,desktop::KeyKind::Copy};
    auto shortcut=keyboardEvents(copy,winLatched);
    require(!keyboard.send(shortcut) && sent.empty(),"a blocked clipboard transition cannot leak Ctrl down or a modified C shortcut");
    require(keyboard.holds(VK_LWIN) && !keyboard.holds(VK_LCONTROL),"blocked clipboard transition preserves the prior modifier state");
    physical[VK_LWIN]=false; require(keyboard.release(),"clipboard collision cleanup succeeds after physical release");
    physical['C']=true; sent.clear();
    require(!keyboard.send({virtualKeyEvent('C'),virtualKeyEvent('C',true)}) && sent.empty(),"VR character click cannot interrupt the same physical key being held");
    physical['C']=false;
    require(keyboard.send({virtualKeyEvent('C'),virtualKeyEvent('C',true)}) && sent.size()==2,"same character can be typed after physical release");
}
