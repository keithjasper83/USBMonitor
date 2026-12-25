// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "windows.hpp"
#define NOMINMAX
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>

namespace kw::usb {
namespace {
constexpr GUID ucx{0x36da592d,0xe43a,0x4e28,{0xaf,0x6f,0x4b,0xc5,0x7c,0x5a,0x11,0xe8}};
template<class T> std::optional<T> load(std::span<const uint8_t> data, size_t offset) {
    if (offset > data.size() || sizeof(T) > data.size()-offset) return {};
    T value{};
    std::memcpy(&value,data.data()+offset,sizeof(T));
    return value;
}
}

struct Traffic::Trace {
    struct Session {
        EVENT_TRACE_PROPERTIES properties{};
        wchar_t name[80]{};
    } session;
    struct Controller { uint32_t bus, device, function; };
    TRACEHANDLE producer = 0, consumer = INVALID_PROCESSTRACE_HANDLE;
    std::atomic<unsigned long> error{ERROR_SUCCESS};
    std::atomic<bool> stopping{false};
    std::thread worker;
    std::mutex mutex;
    unsigned long lost = 0;
    std::map<uint64_t,Controller> controllers;
    std::map<uint64_t,Location> addresses;
    std::map<Location,Transfer> counters;

    Trace() {
        swprintf_s(session.name,L"UsbMonitor-%lu",GetCurrentProcessId());
        auto& props = session.properties;
        props.Wnode.BufferSize = sizeof(session);
        props.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        props.Wnode.ClientContext = 1;
        props.LoggerNameOffset = offsetof(Session,name);
        props.LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
        props.FlushTimer = 1;
        props.BufferSize = 64;
        props.MinimumBuffers = 16;
        props.MaximumBuffers = 64;
        error = StartTraceW(&producer,session.name,&props);
        if (error != ERROR_SUCCESS) { producer = 0; return; }
        EVENT_TRACE_LOGFILEW input{};
        input.LoggerName = session.name;
        input.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME|PROCESS_TRACE_MODE_EVENT_RECORD;
        input.Context = this;
        input.EventRecordCallback = event_callback;
        input.BufferCallback = buffer_callback;
        consumer = OpenTraceW(&input);
        if (consumer == INVALID_PROCESSTRACE_HANDLE) { error = GetLastError(); return; }
        // Header and rundown events contain transfer sizes and topology, and omit USB payload data.
        error = EnableTraceEx2(producer,&ucx,EVENT_CONTROL_CODE_ENABLE_PROVIDER,TRACE_LEVEL_INFORMATION,0x8040,0,0,nullptr);
        if (error != ERROR_SUCCESS) return;
        worker = std::thread([this] {
            auto result = ProcessTrace(&consumer,1,nullptr,nullptr);
            if (!stopping && result != ERROR_SUCCESS) error = result;
        });
    }

    ~Trace() {
        stopping = true;
        if (producer) ControlTraceW(producer,session.name,&session.properties,EVENT_TRACE_CONTROL_STOP);
        if (consumer != INVALID_PROCESSTRACE_HANDLE) CloseTrace(consumer);
        if (worker.joinable()) worker.join();
    }

    static void WINAPI event_callback(EVENT_RECORD* event) {
        static_cast<Trace*>(event->UserContext)->update(*event);
    }

    static ULONG WINAPI buffer_callback(EVENT_TRACE_LOGFILEW* state) {
        auto& trace = *static_cast<Trace*>(state->Context);
        std::lock_guard lock(trace.mutex);
        trace.lost = state->EventsLost;
        return TRUE;
    }

    void update(const EVENT_RECORD& event) {
        if (!IsEqualGUID(event.EventHeader.ProviderId,ucx) ||
            !(event.EventHeader.Flags & EVENT_HEADER_FLAG_64_BIT_HEADER)) return;
        const auto id = event.EventHeader.EventDescriptor.Id;
        auto data = std::span(static_cast<const uint8_t*>(event.UserData),event.UserDataLength);
        std::lock_guard lock(mutex);
        if (id == 3 && data.size() >= 24 && load<uint32_t>(data,8) == 1u) {
            controllers[*load<uint64_t>(data,0)] = {*load<uint32_t>(data,12),*load<uint32_t>(data,16),*load<uint32_t>(data,20)};
            return;
        }
        if (id == 5 && data.size() >= 32) {
            auto controller = controllers.find(*load<uint64_t>(data,0));
            auto depth = *load<uint32_t>(data,28);
            if (controller == controllers.end() || depth == 0 || depth > 6 || data.size() < 32+depth*4) return;
            const auto key = *load<uint64_t>(data,16);
            const auto& [bus,dev,fn] = controller->second;
            Location location{bus,dev,fn,{}};
            for (uint32_t index = 0; index < depth; ++index)
                location.ports.push_back(*load<uint32_t>(data,32+index*4));
            // An xHCI branch can reuse a path after disconnect. Start a new counter there.
            for (auto it = addresses.begin(); it != addresses.end();) {
                if (it->first != key && it->second == location) {
                    counters.erase(location);
                    it = addresses.erase(it);
                } else ++it;
            }
            counters.try_emplace(location);
            addresses.insert_or_assign(key,std::move(location));
            return;
        }
        if ((id != 21 && id != 24 && id != 27 && id != 31) || event.EventHeader.EventDescriptor.Version > 1) return;
        auto key = load<uint64_t>(data,8);
        if (!key) return;
        auto address = addresses.find(*key);
        if (address == addresses.end()) return;
        // After five pointers, the event contains the native 64-bit URB.
        const size_t base = 40 + (id == 31 ? 2 : 0);
        auto status = load<uint32_t>(data,base+4);
        auto flags = load<uint32_t>(data,base+32);
        auto length = load<uint32_t>(data,base+36);
        if (!status || *status != 0 || !flags || !length) return;
        uint64_t bytes = *length;
        if (id == 31 && (*flags & 1)) {
            // An isochronous IN URB reports actual bytes per completed packet.
            const auto packet_count = *load<uint16_t>(data,40);
            constexpr size_t packets = 140;
            if (data.size() < base+packets+static_cast<size_t>(packet_count)*12) return;
            bytes = 0;
            for (size_t index = 0; index < packet_count; ++index) {
                auto offset = base+packets+index*12;
                if (*load<uint32_t>(data,offset+8) == 0) bytes += *load<uint32_t>(data,offset+4);
            }
        }
        auto& total = counters[address->second];
        if (*flags & 1) total.received += bytes;
        else total.sent += bytes;
    }
};

Traffic::Traffic() : trace_(std::make_unique<Trace>()) {}
Traffic::~Traffic() = default;
unsigned long Traffic::status() const { return trace_->error; }
TrafficSnapshot Traffic::snapshot() const {
    std::lock_guard lock(trace_->mutex);
    return {trace_->counters,trace_->lost};
}
}
