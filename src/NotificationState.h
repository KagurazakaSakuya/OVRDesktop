#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include <set>
#include <array>

namespace desktop {
struct NotificationChange {
    uint32_t id=0;
    bool added=false;
    uint64_t sequence=0;
    int64_t observed=0;
};
// Shared by the worker and Windows event callback. An event received during a
// collection read remains pending; starting the next read consumes it.
class NotificationChangeSignal {
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    uint64_t requested_=0,consumed_=0;
    std::map<uint32_t,NotificationChange> changes_;
    std::atomic<bool> stopped_{false};
public:
    void request() {
        { std::lock_guard<std::mutex> lock(mutex_); ++requested_; }
        wake_.notify_all();
    }
    void request(uint32_t id,bool added,int64_t observed) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            changes_.insert_or_assign(id,NotificationChange{id,added,++requested_,observed});
            // Only the latest change for each ID matters. Bound even a long
            // burst while the collection API is blocked.
            if(changes_.size()>256) {
                auto oldest=std::min_element(changes_.begin(),changes_.end(),[](const auto& a,const auto& b) {
                    return a.second.sequence<b.second.sequence;
                });
                changes_.erase(oldest);
            }
        }
        wake_.notify_all();
    }
    std::vector<NotificationChange> changes(int64_t now) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<NotificationChange> result;
        for(auto it=changes_.begin();it!=changes_.end();) {
            if(now-it->second.observed>150000000) it=changes_.erase(it);
            else { result.push_back(it->second); ++it; }
        }
        return result;
    }
    void acknowledge(uint32_t id,uint64_t sequence) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto change=changes_.find(id);
        if(change!=changes_.end() && change->second.sequence==sequence) changes_.erase(change);
    }
    void clearChanges() { std::lock_guard<std::mutex> lock(mutex_); changes_.clear(); }
    uint64_t beginRead() {
        std::lock_guard<std::mutex> lock(mutex_);
        consumed_=requested_; return requested_;
    }
    bool changedSince(uint64_t read) const {
        std::lock_guard<std::mutex> lock(mutex_); return requested_!=read;
    }
    bool wait(int ms,bool acceptRefresh=false) {
        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait_for(lock,std::chrono::milliseconds(ms),[&]() {
            return stopped() || (acceptRefresh && requested_!=consumed_);
        });
        return stopped();
    }
    bool stopped() const { return stopped_.load(std::memory_order_relaxed); }
    void stop() {
        { std::lock_guard<std::mutex> lock(mutex_); stopped_=true; }
        wake_.notify_all();
    }
};
struct NotificationText {
    uint32_t id=0;
    int64_t created=0;
    std::wstring app,body;
    uint64_t changeSequence=0,revision=0;
    uint64_t arrivalGeneration=0;
    int64_t received=0;
    bool contentRead=false;
};
// Updated on the reader thread under its mutex. No notification text is persisted.
class NotificationInbox {
    bool initialized_=false,eligible_=false;
    int64_t after_=0;
    struct Seen {
        int64_t created=0;
        uint64_t generation=0,signature=0,revision=0,changeSequence=0;
        std::array<uint64_t,4> versions{};
        size_t versionCount=0,versionNext=0;
        bool present=false,contentKnown=false,contentPending=false;
        uint64_t arrivalGeneration=0,arrivalSequence=0;
        int64_t received=0,arrivalCreated=0;
    };
    uint64_t generation_=0,revision_=0;
    struct Order { int64_t received=0,created=0; uint64_t sequence=0,generation=0; };
    Order latest_;
    uint64_t displayFloor_=0;
    uint64_t highestEventSequence_=0,minimumEventSequence_=0;
    static bool less(const Order& a,const Order& b) {
        if(a.sequence && b.sequence && a.sequence!=b.sequence) return a.sequence<b.sequence;
        if(!a.sequence && !b.sequence && a.generation!=b.generation) return a.generation<b.generation;
        if(a.received!=b.received) return a.received<b.received;
        if(a.generation!=b.generation) return a.generation<b.generation;
        return a.created<b.created;
    }
    static Order order(const NotificationText& text) { return {text.received,text.created,text.changeSequence,text.arrivalGeneration}; }
    std::map<uint32_t,Seen> seen_;
    std::optional<NotificationText> pending_;
public:
    static uint64_t signature(const NotificationText& text) {
        uint64_t value=14695981039346656037ull;
        auto append=[&](const std::wstring& part) {
            for(wchar_t character:part) { value^=uint16_t(character); value*=1099511628211ull; }
            value^=0xffff; value*=1099511628211ull;
        };
        append(text.app); append(text.body); return value;
    }
    void eligible(bool value,int64_t now) {
        if(eligible_==value) return;
        eligible_=value; after_=now; pending_.reset();
        latest_={}; displayFloor_=++revision_;
        minimumEventSequence_=highestEventSequence_;
        // Content may have changed while the desktop was visible. Its first
        // hidden read fingerprints those rows without replaying their updates.
        for(auto& entry:seen_) { entry.second.contentKnown=false; entry.second.contentPending=false; }
    }
    void reset() {
        initialized_=false; seen_.clear(); pending_.reset(); latest_={}; displayFloor_=++revision_;
        minimumEventSequence_=highestEventSequence_;
    }
    void remove(uint32_t id) {
        auto found=seen_.find(id);
        if(found!=seen_.end()) {
            if(found->second.present) found->second.revision=++revision_;
            found->second.present=false; found->second.contentPending=false;
        }
        if(pending_ && pending_->id==id) pending_.reset();
    }
    void invalidate(uint32_t id,uint64_t sequence,int64_t observed=0) {
        highestEventSequence_=std::max(highestEventSequence_,sequence);
        if(sequence<=minimumEventSequence_) return;
        const Order changed{observed,0,sequence,0};
        if(eligible_ && observed>=after_ && less(latest_,changed)) {
            latest_=changed; pending_.reset(); displayFloor_=++revision_;
        }
        auto found=seen_.find(id);
        if(found!=seen_.end() && found->second.changeSequence<sequence) found->second.revision=++revision_;
        if(pending_ && pending_->id==id && sequence>pending_->changeSequence) pending_.reset();
    }
    bool current(const NotificationText& text) const {
        auto found=seen_.find(text.id);
        return eligible_ && text.revision>displayFloor_ && found!=seen_.end() && found->second.present && found->second.revision==text.revision;
    }
    std::set<uint32_t> probeIds(size_t limit=16) const {
        std::vector<std::pair<int64_t,uint32_t>> newest;
        for(const auto& entry:seen_) if(entry.second.present) newest.push_back({entry.second.created,entry.first});
        std::sort(newest.begin(),newest.end(),std::greater<>());
        std::set<uint32_t> result;
        for(size_t i=0;i<std::min(limit,newest.size());++i) result.insert(newest[i].second);
        return result;
    }
    bool pending() const { return pending_.has_value(); }
    // Windows app/visual/text properties are comparatively expensive COM reads.
    // Classify the cheap ID/time metadata first, and only decode deliverable rows.
    bool wantsText(uint32_t id,int64_t created,uint64_t changeSequence=0) const {
        if(!eligible_) return false;
        auto old=seen_.find(id);
        if(old!=seen_.end() && old->second.contentPending) return true;
        if(changeSequence>minimumEventSequence_ && (old==seen_.end() || old->second.changeSequence<changeSequence)) return true;
        if(!initialized_) return false;
        if(created<after_) return false;
        return old==seen_.end() || old->second.created!=created;
    }
    void snapshot(std::vector<NotificationText> rows,int64_t now=0,bool complete=true) {
        ++generation_;
        std::vector<NotificationText> fresh;
        for(auto& row:rows) {
            if(row.changeSequence && (row.received<after_ || row.changeSequence<=minimumEventSequence_)) { row.changeSequence=0; row.received=0; }
            highestEventSequence_=std::max(highestEventSequence_,row.changeSequence);
            auto old=seen_.find(row.id);
            const bool read=row.contentRead || !row.body.empty();
            const auto fingerprint=read?signature(row):0;
            const bool priorVersion=old!=seen_.end() && std::find(old->second.versions.begin(),old->second.versions.begin()+old->second.versionCount,fingerprint)!=old->second.versions.begin()+old->second.versionCount;
            const bool newEvent=row.changeSequence && (old==seen_.end() || old->second.changeSequence<row.changeSequence);
            if(old!=seen_.end() && !old->second.present && old->second.created==row.created && !newEvent && (!read || priorVersion)) {
                old->second.generation=generation_; continue;
            }
            // Delayed snapshots can return an earlier version of the same ID.
            // A real Added event distinguishes an intentional same-text repost.
            if(read && priorVersion && old->second.contentKnown && old->second.signature!=fingerprint && !newEvent) {
                old->second.generation=generation_; old->second.present=true; continue;
            }
            const bool contentChanged=old!=seen_.end() && old->second.contentKnown && read && old->second.signature!=fingerprint;
            bool wanted=wantsText(row.id,row.created,row.changeSequence) || (initialized_ && eligible_ && contentChanged);
            auto& seen=seen_[row.id];
            if(wanted && (!seen.contentPending || (row.changeSequence && row.changeSequence!=seen.arrivalSequence))) {
                seen.arrivalGeneration=0; seen.arrivalSequence=row.changeSequence;
                // An unexplained first collection row may be a delayed old
                // snapshot. Only an Added event or a known content update is
                // evidence of new arrival independent of CreationTime.
                seen.received=row.received?row.received:(contentChanged && now?now:row.created);
                seen.arrivalCreated=row.created;
            }
            if(seen.created!=row.created) seen.contentKnown=false;
            seen.created=row.created; seen.generation=generation_; seen.present=true;
            if(read) {
                seen.signature=fingerprint; seen.contentKnown=true;
                if(!priorVersion) {
                    seen.versions[seen.versionNext]=fingerprint;
                    seen.versionNext=(seen.versionNext+1)%seen.versions.size();
                    seen.versionCount=std::min(seen.versionCount+1,seen.versions.size());
                }
            }
            if(wanted && !read) seen.contentPending=true;
            if(read) seen.contentPending=false;
            if(row.changeSequence && read) seen.changeSequence=std::max(seen.changeSequence,row.changeSequence);
            if(wanted && read) {
                seen.revision=++revision_;
                // An update can retain its original CreationTime. Expire it
                // from the observed update, not the age of its first version.
                row.received=seen.received; row.changeSequence=seen.arrivalSequence; row.arrivalGeneration=seen.arrivalGeneration;
                row.revision=seen.revision;
                if(!row.body.empty() && !less(order(row),latest_)) fresh.push_back(std::move(row));
                else if(pending_ && pending_->id==row.id) pending_.reset();
            }
        }
        // Retain map nodes on unchanged snapshots instead of reallocating the
        // entire notification inventory every half second.
        for(auto it=seen_.begin();it!=seen_.end();) {
            if(complete && it->second.generation!=generation_) {
                if(it->second.present) it->second.revision=++revision_;
                it->second.present=false; it->second.contentPending=false;
            }
            ++it;
        }
        if(pending_ && !current(*pending_)) pending_.reset();
        // Remember removed IDs briefly so a delayed collection cannot resurrect
        // an already-dismissed card. Current metadata is retained, text is not.
        while(seen_.size()>1024) {
            auto oldest=seen_.end();
            for(auto it=seen_.begin();it!=seen_.end();++it) if(!it->second.present && (oldest==seen_.end() || it->second.generation<oldest->second.generation)) oldest=it;
            if(oldest==seen_.end()) break;
            seen_.erase(oldest);
        }
        if(!fresh.empty()) {
            // A live VR toast follows the newest Windows notification. Keeping
            // a FIFO here made A/B wait for earlier five-second cards after C
            // had already arrived; one latest item also bounds burst work.
            auto newest=std::max_element(fresh.begin(),fresh.end(),[](const auto& a,const auto& b) {
                return less(order(a),order(b));
            });
            latest_=order(*newest);
            pending_=std::move(*newest);
        }
        initialized_=true;
    }
    std::optional<NotificationText> take(int64_t now) {
        if(pending_ && now-pending_->received>150000000) pending_.reset();
        if(!eligible_ || !pending_) return {};
        auto value=std::move(pending_); pending_.reset(); return value;
    }
};
}
