#pragma once
#include <future>
#include <thread>
inline void testNotificationPerformance() {
    using namespace desktop;
    NotificationInbox inbox;
    inbox.eligible(true,100);
    require(!inbox.wantsText(1,101),"startup history does not require app or body COM reads");
    inbox.snapshot({{1,101,L"",L""}});
    require(!inbox.wantsText(1,101),"unchanged notification only requires ID and timestamp");
    require(!inbox.wantsText(2,99),"notification predating hidden transition requires no text decoding");
    require(inbox.wantsText(2,102),"new eligible notification requires app and body");
    inbox.snapshot({{1,101,L"",L""},{2,102,L"Chat",L"New"}});
    require(inbox.pending(),"queue fast-path reflects new notification");
    inbox.snapshot({{1,101,L"",L""},{2,102,L"",L""}});
    auto text=inbox.take(103);
    require(text && text->app==L"Chat" && text->body==L"New","metadata-only refresh preserves queued content");
    require(!inbox.pending(),"drained queue bypasses render-thread mutex");
    for(int i=0;i<1000;++i) {
        require(!inbox.wantsText(1,101) && !inbox.wantsText(2,102),"stable inventories perform no redundant content decoding");
        inbox.snapshot({{1,101,L"",L""},{2,102,L"",L""}});
        require(!inbox.pending(),"stable inventories do not repeat a toast");
    }
    inbox.eligible(false,110);
    require(!inbox.wantsText(3,111),"visible desktop needs no content reads");
    // The worker skips complete collection reads while visible; there is no
    // intermediate snapshot between these two eligibility changes.
    inbox.eligible(true,120);
    require(!inbox.wantsText(3,111),"skipping visible snapshots cannot replay visible-phase notifications");
    require(inbox.wantsText(4,121),"first hidden refresh accepts a newly arriving notification");
    inbox.snapshot({{3,111,L"",L""},{4,121,L"Chat",L"After hiding"}});
    text=inbox.take(122);
    require(text && text->id==4,"only hidden-phase notification reaches queue");
    require(inbox.wantsText(4,123),"reused ID with new creation time still decodes");
    inbox.snapshot({{4,123,L"Chat",L"Replacement"}});
    require(inbox.take(124)->body==L"Replacement","reused ID remains deliverable with cached inventory");
    inbox.reset();
    require(!inbox.wantsText(5,125),"permission re-grant starts with metadata-only baseline");
    inbox.snapshot({{5,125,L"",L""}});
    require(!inbox.pending() && !inbox.wantsText(5,125),"permission baseline is not replayed");
    require(inbox.wantsText(6,126),"new post-baseline notification remains deliverable");

    NotificationInbox replacements;
    replacements.eligible(true,1000);
    replacements.snapshot({{7,900,L"Chat",L"History"}},1000);
    require(!replacements.take(1001),"content fingerprint baseline never replays historical text");
    replacements.snapshot({{7,900,L"Chat",L"Updated A"}},1002);
    auto updated=replacements.take(1003);
    require(updated && updated->body==L"Updated A" && updated->received==1002,"same ID and creation time updates from content signature");
    require(replacements.current(*updated),"delivered revision remains valid in inventory");
    replacements.snapshot({{7,900,L"Chat",L"Updated B"}},1004);
    require(!replacements.current(*updated),"same ID replacement invalidates old displayed revision");
    updated=replacements.take(1005);
    require(updated && updated->body==L"Updated B","same ID update immediately replaces its predecessor");
    replacements.snapshot({{7,900,L"Chat",L"Updated A"}},1006);
    require(!replacements.take(1007) && replacements.current(*updated),"a delayed old content snapshot cannot restore A after B");
    replacements.snapshot({},1008);
    require(!replacements.current(*updated),"Windows removal immediately invalidates displayed card");
    replacements.snapshot({{7,900,L"Chat",L"Updated B"}},1009);
    require(!replacements.take(1010) && !replacements.current(*updated),"removed versions never replay or become current from a stale collection");
    for(int iteration=0;iteration<50;++iteration) {
        replacements.snapshot({},1010);
        replacements.snapshot({{7,900,L"",L""}},1010);
        replacements.snapshot({{7,900,L"Chat",L"Updated B"}},1010);
        require(!replacements.current(*updated) && !replacements.pending(),"repeated missing/metadata/content stale snapshots cannot resurrect a dismissed revision");
    }
    desktop::NotificationText eventVersion{7,900,L"Chat",L"Event replacement"};
    eventVersion.changeSequence=11; eventVersion.received=1011;
    replacements.snapshot({eventVersion},1012);
    updated=replacements.take(1013);
    require(updated && updated->body==L"Event replacement","fresh event accepts replacement with unchanged old CreationTime");
    replacements.snapshot({{8,1100,L"Chat",L"New ID A"}},1100);
    require(replacements.take(1101)->id==8,"fresh normal ID remains deliverable");
    desktop::NotificationText olderTime{9,1050,L"Chat",L"New ID B"};
    olderTime.changeSequence=12; olderTime.received=1102;
    replacements.snapshot({olderTime},1103);
    require(replacements.take(1104)->id==9,"later arrival with older CreationTime is not suppressed by high-water timestamp");
    NotificationInbox delayed;
    delayed.eligible(true,100); delayed.snapshot({});
    delayed.snapshot({{1,110,L"",L""},{2,120,L"Chat",L"C"}},125);
    auto latest=delayed.take(126);
    require(latest && latest->id==2,"C is delivered while older A content is temporarily unavailable");
    delayed.snapshot({{1,110,L"Chat",L"A"},{2,120,L"",L""}},130);
    require(!delayed.take(131),"late older content retry cannot replace an already-delivered C");
    delayed.snapshot({{3,115,L"Chat",L"New arrival with older CreationTime"}},132);
    require(!delayed.take(133),"an unexplained late collection row with older CreationTime cannot resurrect A after C");
    NotificationInbox startupArrival;
    startupArrival.eligible(true,100);
    desktop::NotificationText startupEvent{50,90,L"Chat",L"After startup"};
    startupEvent.changeSequence=1; startupEvent.received=101;
    startupArrival.snapshot({{49,80,L"Chat",L"Old history"},startupEvent},102);
    auto startupText=startupArrival.take(103);
    require(startupText && startupText->id==50,"post-eligibility Added event is not lost during first baseline");
    startupArrival.reset(); startupEvent.received=99;
    startupArrival.snapshot({startupEvent},104);
    require(!startupArrival.take(105),"pre-eligibility event remains startup history");
    NotificationInbox eventDelayed;
    eventDelayed.eligible(true,100); eventDelayed.snapshot({});
    desktop::NotificationText eventA{1,100,L"",L""},eventC{2,100,L"Chat",L"C"};
    eventA.changeSequence=1; eventA.received=110; eventC.changeSequence=2; eventC.received=120;
    eventDelayed.snapshot({eventA,eventC},125);
    auto eventLatest=eventDelayed.take(126);
    require(eventLatest && eventLatest->id==2,"newest event C wins while A event text is unavailable");
    eventA.app=L"Chat"; eventA.body=L"A";
    eventDelayed.snapshot({eventA,eventC},130);
    require(!eventDelayed.take(131),"retrying earlier event sequence cannot replace delivered C");
    eventDelayed.invalidate(3,3,132);
    require(!eventDelayed.current(*eventLatest) && !eventDelayed.pending(),"new event immediately clears older pending/displayed notification before collection completion");
    replacements.snapshot({{10,1105,L"",L""}},1105);
    require(replacements.wantsText(10,1105),"transient content failure remains retryable after metadata publication");
    replacements.snapshot({{10,1105,L"Chat",L"Retried"}},1106);
    updated=replacements.take(1107);
    require(updated && updated->body==L"Retried","retry delivers notification without resetting the listener baseline");
    replacements.snapshot({},1108,false);
    require(replacements.current(*updated),"partial metadata failure cannot falsely remove existing displayed card");
    replacements.eligible(false,1110); replacements.eligible(true,1120);
    replacements.snapshot({{10,1105,L"Chat",L"Updated while visible"}},1121);
    require(!replacements.take(1122),"hiding the desktop does not replay same ID visible-era updates");
    desktop::NotificationText hiddenUpdate{10,1105,L"Chat",L"After hidden"};
    hiddenUpdate.changeSequence=13; hiddenUpdate.received=1123;
    replacements.snapshot({hiddenUpdate},1124);
    updated=replacements.take(1125);
    require(updated && updated->body==L"After hidden","hidden-era same ID event is accepted after baseline suppression");
    replacements.remove(10);
    require(!replacements.current(*updated) && !replacements.pending(),"remove event drops queued content and current revision without a collection");
    replacements.reset();
    replacements.snapshot({hiddenUpdate},1126);
    require(!replacements.take(1127) && !replacements.current(*updated),"permission revocation drops text and regrant suppresses old versions");

    NotificationChangeSignal changes;
    auto firstRead=changes.beginRead();
    require(!changes.changedSince(firstRead),"a stable notification read needs no immediate refresh");
    changes.request(); changes.request();
    require(changes.changedSince(firstRead),"notification changes during collection remain pending");
    // An already-pending change must wake immediately even if its callback ran
    // before the worker entered its condition-variable wait.
    std::promise<bool> refreshed;
    auto refreshResult=refreshed.get_future();
    std::thread refreshing([&]() { refreshed.set_value(changes.wait(5000,true)); });
    auto refreshStatus=refreshResult.wait_for(std::chrono::milliseconds(500));
    changes.stop(); refreshing.join();
    require(refreshStatus==std::future_status::ready && !refreshResult.get(),"pending notification callback bypasses the 500 ms polling sleep");
    auto nextRead=changes.beginRead();
    require(!changes.changedSince(nextRead),"starting the next collection coalesces earlier callbacks");
    changes.request();
    require(changes.changedSince(nextRead),"a callback arriving after a read starts cannot be consumed by that read");

    NotificationChangeSignal eventChanges;
    eventChanges.request(7,true,2000); eventChanges.request(7,false,2001); eventChanges.request(7,true,2002);
    auto notifications=eventChanges.changes(2003);
    require(notifications.size()==1 && notifications.front().added && notifications.front().observed==2002,"event bursts coalesce to newest per-ID change");
    auto eventRead=eventChanges.beginRead();
    require(eventChanges.changes(2003).size()==1,"starting a snapshot cannot lose its unprocessed event details");
    eventChanges.request(7,true,2004);
    eventChanges.acknowledge(7,notifications.front().sequence);
    require(eventChanges.changedSince(eventRead) && eventChanges.changes(2005).size()==1,"acknowledging old snapshot cannot consume a concurrent replacement");
    for(uint32_t id=10;id<400;++id) eventChanges.request(id,true,2010);
    require(eventChanges.changes(2011).size()==256,"event state stays bounded during a blocked snapshot");
    require(eventChanges.changes(150002012).empty(),"expired event hints cannot resurrect old history");

    NotificationChangeSignal stopping;
    std::promise<bool> stopped;
    auto stopResult=stopped.get_future();
    std::thread waiting([&]() { stopped.set_value(stopping.wait(5000)); });
    stopping.stop();
    auto stopStatus=stopResult.wait_for(std::chrono::milliseconds(500));
    waiting.join();
    require(stopStatus==std::future_status::ready && stopResult.get(),"reader shutdown interrupts an in-flight operation wait");
}
