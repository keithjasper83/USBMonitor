// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "windows.hpp"
#define NOMINMAX
#include <windows.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#include <usb.h>
#include <usbioctl.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>

namespace kw::usb {
namespace {
constexpr GUID usb_hub{0xf18a0e88,0xc30c,0x11d0,{0x88,0x15,0x00,0xa0,0xc9,0x06,0xbe,0xd8}};
constexpr std::wstring_view unknown = L"Unavailable";

struct Hub {
    HANDLE handle = INVALID_HANDLE_VALUE;
    ~Hub() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    Hub(const Hub&) = delete;
    explicit Hub(const wchar_t* path) {
        handle = CreateFileW(path,0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
    }
    template<class T> bool query(DWORD operation, T& value) const {
        DWORD returned = 0;
        return handle != INVALID_HANDLE_VALUE && DeviceIoControl(handle,operation,&value,sizeof(value),
            &value,sizeof(value),&returned,nullptr) && returned >= sizeof(value);
    }
};

std::wstring property(DEVINST node, const DEVPROPKEY& key) {
    std::array<wchar_t,1024> buffer{};
    ULONG size = sizeof(buffer);
    DEVPROPTYPE type = 0;
    if (CM_Get_DevNode_PropertyW(node,&key,&type,reinterpret_cast<PBYTE>(buffer.data()),&size,0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_STRING || size < sizeof(wchar_t)) return {};
    buffer.back() = 0;
    return buffer.data();
}

std::optional<ULONG> number(DEVINST node, const DEVPROPKEY& key) {
    ULONG result = 0, size = sizeof(result);
    DEVPROPTYPE type = 0;
    if (CM_Get_DevNode_PropertyW(node,&key,&type,reinterpret_cast<PBYTE>(&result),&size,0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_UINT32 || size != sizeof(result)) return {};
    return result;
}

std::wstring id(DEVINST node) {
    wchar_t result[MAX_DEVICE_ID_LEN]{};
    if (CM_Get_Device_IDW(node,result,MAX_DEVICE_ID_LEN,0) != CR_SUCCESS) return {};
    return result;
}

std::wstring hub_path(std::wstring instance) {
    ULONG size = 0;
    auto interface_id = usb_hub;
    if (CM_Get_Device_Interface_List_SizeW(&size,&interface_id,instance.data(),0) != CR_SUCCESS || size < 2) return {};
    std::vector<wchar_t> list(size);
    if (CM_Get_Device_Interface_ListW(&interface_id,instance.data(),list.data(),size,0) != CR_SUCCESS) return {};
    return list.data();
}

std::optional<Location> topology(DEVINST node) {
    std::vector<uint32_t> ports;
    auto current = id(node);
    for (int level = 0; level < 8 && !current.starts_with(L"USB\\ROOT_HUB"); ++level) {
        auto port = number(node,DEVPKEY_Device_Address);
        DEVINST parent = 0;
        if (!port || !*port || CM_Get_Parent(&parent,node,0) != CR_SUCCESS) return {};
        ports.push_back(*port);
        node = parent;
        current = id(node);
    }
    DEVINST controller = 0;
    if (!current.starts_with(L"USB\\ROOT_HUB") || CM_Get_Parent(&controller,node,0) != CR_SUCCESS ||
        !id(controller).starts_with(L"PCI\\")) return {};
    auto bus = number(controller,DEVPKEY_Device_BusNumber);
    auto address = number(controller,DEVPKEY_Device_Address);
    if (!bus || !address) return {};
    std::reverse(ports.begin(),ports.end());
    return Location{*bus,*address >> 16,*address & 0xffff,std::move(ports)};
}

std::wstring port_path(const std::optional<Location>& location, unsigned port) {
    if (!location) return L"Port " + std::to_wstring(port);
    std::wstring result = L"Bus " + std::to_wstring(location->bus) + L":" +
        std::to_wstring(location->device) + L"." + std::to_wstring(location->function) + L"  /  ";
    for (auto step : location->ports) {
        if (result.back() != L' ') result += L".";
        result += std::to_wstring(step);
    }
    return result;
}

template<size_t capacity = 255>
std::vector<uint8_t> descriptor(const Hub& hub, unsigned port, uint8_t type, uint8_t index, uint16_t lang) {
    alignas(USB_DESCRIPTOR_REQUEST) std::array<uint8_t,sizeof(USB_DESCRIPTOR_REQUEST)+capacity> request{};
    auto& header = *reinterpret_cast<USB_DESCRIPTOR_REQUEST*>(request.data());
    auto data = request.data()+sizeof(USB_DESCRIPTOR_REQUEST);
    header.ConnectionIndex = port;
    header.SetupPacket.wValue = static_cast<USHORT>((type << 8) | index);
    header.SetupPacket.wIndex = lang;
    header.SetupPacket.wLength = capacity;
    DWORD returned = 0;
    if (hub.handle == INVALID_HANDLE_VALUE || !DeviceIoControl(hub.handle,IOCTL_USB_GET_DESCRIPTOR_FROM_NODE_CONNECTION,
        request.data(),static_cast<DWORD>(request.size()),request.data(),static_cast<DWORD>(request.size()),&returned,nullptr) ||
        returned < sizeof(USB_DESCRIPTOR_REQUEST)+2 || data[1] != type) return {};
    auto size = std::min({static_cast<size_t>(returned-sizeof(USB_DESCRIPTOR_REQUEST)),
                          static_cast<size_t>(data[0]),capacity});
    return {data,data+size};
}

std::wstring product(const Hub& hub, unsigned port, uint8_t index) {
    if (!index) return {};
    const auto langs = descriptor(hub,port,USB_STRING_DESCRIPTOR_TYPE,0,0);
    if (langs.size() < 4) return {};
    const auto lang = static_cast<uint16_t>(langs[2] | (langs[3] << 8));
    const auto bytes = descriptor(hub,port,USB_STRING_DESCRIPTOR_TYPE,index,lang);
    if (bytes.size() < 4 || bytes.size()%2) return {};
    std::wstring text((bytes.size()-2)/sizeof(wchar_t),L' ');
    std::memcpy(text.data(),bytes.data()+2,text.size()*sizeof(wchar_t));
    for (auto& ch : text) if (ch < 32) ch = L' ';
    return text;
}

struct Connector {
    ConnectorType kind = ConnectorType::unknown;
    std::wstring companion_hub, companion_path;
    unsigned companion_port = 0;
};

std::optional<Connector> connector(const Hub& hub, unsigned port) {
    using Properties = USB_PORT_CONNECTOR_PROPERTIES;
    alignas(Properties) std::array<uint8_t,2048> data{};
    auto& properties = *reinterpret_cast<Properties*>(data.data());
    properties.ConnectionIndex = port;
    DWORD returned = 0;
    if (hub.handle == INVALID_HANDLE_VALUE ||
        !DeviceIoControl(hub.handle,IOCTL_USB_GET_PORT_CONNECTOR_PROPERTIES,data.data(),
                         static_cast<DWORD>(data.size()),data.data(),static_cast<DWORD>(data.size()),&returned,nullptr) ||
        returned < sizeof(Properties) || returned > data.size()) return {};
    Connector result{};
    if (!properties.UsbPortProperties.PortIsUserConnectable) result.kind = ConnectorType::internal;
    else if (properties.UsbPortProperties.PortConnectorIsTypeC) result.kind = ConnectorType::usb_c;
    else result.kind = ConnectorType::likely_usb_a;
    if (!properties.CompanionPortNumber) return result;
    const auto chars = (returned - offsetof(Properties,CompanionHubSymbolicLinkName))/sizeof(wchar_t);
    const auto* start = properties.CompanionHubSymbolicLinkName;
    const auto* end = std::find(start,start+chars,L'\0');
    if (end == start || end == start+chars) return result;
    std::wstring path(start,end);
    const auto begin = path.find(L"USB#");
    const auto finish = path.find(L"#{");
    if (begin != std::wstring::npos && finish != std::wstring::npos && finish > begin) {
        result.companion_hub = path.substr(begin,finish-begin);
        std::replace(result.companion_hub.begin(),result.companion_hub.end(),L'#',L'\\');
    }
    result.companion_port = properties.CompanionPortNumber;
    DEVINST node = 0;
    std::optional<Location> location;
    if (!result.companion_hub.empty() &&
        CM_Locate_DevNodeW(&node,result.companion_hub.data(),CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS)
        location = topology(node);
    if (location) location->ports.push_back(result.companion_port);
    result.companion_path = port_path(location,result.companion_port);
    return result;
}

bool companion_supports_superspeed(const std::optional<Connector>& connector_info) {
    if (!connector_info || connector_info->companion_hub.empty()) return false;
    auto path = hub_path(connector_info->companion_hub);
    Hub companion(path.c_str());
    USB_NODE_CONNECTION_INFORMATION_EX_V2 info{};
    info.ConnectionIndex = connector_info->companion_port;
    info.Length = sizeof(info);
    info.SupportedUsbProtocols.Usb300 = 1;
    return companion.query(IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX_V2,info) && info.SupportedUsbProtocols.Usb300;
}

Device inspect(DEVINST node, const std::wstring& instance, const std::wstring& parent,
               unsigned port, std::optional<Connector>& connector_info) {
    Device result{};
    result.instance = instance;
    if (instance.size() >= 21) result.id = instance.substr(8,4) + L":" + instance.substr(17,4);
    result.unidentified = instance.starts_with(L"USB\\VID_0000&PID_");
    result.location = topology(node);
    if (!result.location) {
        auto hub_instance = parent;
        DEVINST hub_node = 0;
        if (CM_Locate_DevNodeW(&hub_node,hub_instance.data(),CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS) {
            result.location = topology(hub_node);
            if (result.location) result.location->ports.push_back(port);
        }
    }
    result.name = property(node,DEVPKEY_Device_FriendlyName);
    if (result.name.empty()) result.name = property(node,DEVPKEY_Device_DeviceDesc);
    result.capability = result.port = result.speed = unknown;
    ULONG status = 0, problem = 0;
    result.failed = CM_Get_DevNode_Status(&status,&problem,node,0) == CR_SUCCESS && problem != 0;
    result.path = port_path(result.location,port);
    Hub hub(hub_path(parent).c_str());
    connector_info = connector(hub,port);
    if (connector_info) {
        result.connector = connector_info->kind;
        result.companion_path = connector_info->companion_path;
    }
    USB_NODE_CONNECTION_INFORMATION_EX_V2 v2{};
    v2.ConnectionIndex = port;
    v2.Length = sizeof(v2);
    v2.SupportedUsbProtocols.Usb300 = 1;
    const bool has_v2 = hub.query(IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX_V2,v2);
    if (has_v2) {
        if (v2.SupportedUsbProtocols.Usb300 || companion_supports_superspeed(connector_info)) result.port = L"5+ Gb/s";
        else if (v2.SupportedUsbProtocols.Usb200) result.port = L"480 Mb/s";
        else if (v2.SupportedUsbProtocols.Usb110) result.port = L"12 Mb/s";
    }
    if (result.unidentified) return result;
    using Connection = USB_NODE_CONNECTION_INFORMATION_EX;
    alignas(Connection) std::array<uint8_t,sizeof(Connection)+32*sizeof(USB_PIPE_INFO)> storage{};
    auto& info = *reinterpret_cast<Connection*>(storage.data());
    info.ConnectionIndex = port;
    DWORD returned = 0;
    if (hub.handle == INVALID_HANDLE_VALUE ||
        !DeviceIoControl(hub.handle,IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX,storage.data(),
            static_cast<DWORD>(storage.size()),storage.data(),static_cast<DWORD>(storage.size()),&returned,nullptr) ||
        returned < sizeof(info) || info.ConnectionStatus != DeviceConnected) return result;
    if (const auto name = product(hub,port,info.DeviceDescriptor.iProduct); !name.empty()) result.name = name;
    if (has_v2 && v2.Flags.DeviceIsOperatingAtSuperSpeedPlusOrHigher) result.link = LinkSpeed::super_plus;
    else if ((has_v2 && v2.Flags.DeviceIsOperatingAtSuperSpeedOrHigher) || info.Speed == 3) result.link = LinkSpeed::super;
    else if (info.Speed == 2) result.link = LinkSpeed::high;
    else if (info.Speed == 1) result.link = LinkSpeed::full;
    else if (info.Speed == 0) result.link = LinkSpeed::low;
    switch (result.link) {
    case LinkSpeed::super_plus: result.speed = L"10+ Gb/s"; break;
    case LinkSpeed::super: result.speed = L"5 Gb/s"; break;
    case LinkSpeed::high: result.speed = L"480 Mb/s"; break;
    case LinkSpeed::full: result.speed = L"12 Mb/s"; break;
    case LinkSpeed::low: result.speed = L"1.5 Mb/s"; break;
    case LinkSpeed::unknown: break;
    }
    if (info.CurrentConfigurationValue && result.link != LinkSpeed::unknown) {
        // Configuration descriptor indexes need not match the selected configuration value.
        for (uint8_t index = 0; index < info.DeviceDescriptor.bNumConfigurations; ++index) {
            const auto config = descriptor<sizeof(USB_CONFIGURATION_DESCRIPTOR)>(
                hub,port,USB_CONFIGURATION_DESCRIPTOR_TYPE,index,0);
            result.power = configuration_power(config,info.CurrentConfigurationValue,result.link);
            if (result.power) break;
        }
    }
    if (has_v2 && v2.Flags.DeviceIsSuperSpeedPlusCapableOrHigher) result.capability = L"10+ Gb/s";
    else if (has_v2 && v2.Flags.DeviceIsSuperSpeedCapableOrHigher) result.capability = L"5 Gb/s";
    else if (info.Speed == 1 && info.DeviceDescriptor.bcdUSB >= 0x0200) {
        if (!descriptor(hub,port,6,0,0).empty()) result.capability = L"480 Mb/s";
        else result.capability = L"12 Mb/s confirmed";
    } else result.capability = result.speed;
    return result;
}

std::vector<std::wstring> instance_list(std::wstring enumerator, ULONG flags) {
    ULONG chars = 0;
    flags |= CM_GETIDLIST_FILTER_ENUMERATOR;
    if (CM_Get_Device_ID_List_SizeW(&chars,enumerator.data(),flags) != CR_SUCCESS || chars < 2) return {};
    std::vector<wchar_t> list(chars);
    if (CM_Get_Device_ID_ListW(enumerator.data(),list.data(),chars,flags) != CR_SUCCESS) return {};
    std::vector<std::wstring> result;
    for (auto* cursor = list.data(); *cursor; cursor += std::wcslen(cursor)+1) result.emplace_back(cursor);
    return result;
}

uint64_t date(DEVINST node, const DEVPROPKEY& key) {
    FILETIME value{};
    ULONG size = sizeof(value);
    DEVPROPTYPE kind = 0;
    if (CM_Get_DevNode_PropertyW(node,&key,&kind,reinterpret_cast<PBYTE>(&value),&size,0) != CR_SUCCESS ||
        kind != DEVPROP_TYPE_FILETIME || size != sizeof(value)) return 0;
    return (static_cast<uint64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime;
}

std::wstring local_date(uint64_t value) {
    FILETIME utc{static_cast<DWORD>(value),static_cast<DWORD>(value >> 32)};
    SYSTEMTIME time{}, local{};
    if (!FileTimeToSystemTime(&utc,&time) || !SystemTimeToTzSpecificLocalTime(nullptr,&time,&local)) return {};
    wchar_t day[64]{}, clock[64]{};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,DATE_SHORTDATE,&local,nullptr,day,64,nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT,0,&local,nullptr,clock,64);
    return std::wstring(day) + L" " + clock;
}

bool same_hub(const std::wstring& a, const std::wstring& b) {
    return !a.empty() && !b.empty() && _wcsicmp(a.c_str(),b.c_str()) == 0;
}

void find_history(Device& device, DEVINST failed_node, const std::wstring& hub, unsigned port,
                  const std::optional<Connector>& other, std::span<std::wstring> history) {
    const auto address_from = [](std::wstring parent, unsigned port_number) {
        for (auto& ch : parent) if (ch >= L'a' && ch <= L'z') ch -= L'a'-L'A';
        return PortAddress{std::move(parent),port_number};
    };
    const auto address = address_from(hub,port);
    const auto companion = other ? std::optional(address_from(other->companion_hub,other->companion_port)) : std::nullopt;
    std::vector<PortObservation> observations;
    std::vector<DEVINST> nodes;
    for (auto& instance : history) {
        if (!instance.starts_with(L"USB\\VID_") || instance.starts_with(L"USB\\VID_0000&PID_") ||
            instance.find(L"&MI_") != std::wstring::npos || instance.size() < 21) continue;
        DEVINST node = 0;
        if (CM_Locate_DevNodeW(&node,instance.data(),CM_LOCATE_DEVNODE_PHANTOM) != CR_SUCCESS) continue;
        const auto candidate = address_from(property(node,DEVPKEY_Device_Parent),
                                            number(node,DEVPKEY_Device_Address).value_or(0));
        if (candidate != address && candidate != companion) continue;
        observations.push_back({candidate,std::max(date(node,DEVPKEY_Device_LastArrivalDate),
                                                  date(node,DEVPKEY_Device_LastRemovalDate))});
        nodes.push_back(node);
    }
    const auto best_index = last_recognised(address,companion,date(failed_node,DEVPKEY_Device_LastArrivalDate),observations);
    if (!best_index) return;
    const auto selected = nodes[*best_index];
    const auto best = id(selected);
    device.prior_name = property(selected,DEVPKEY_Device_FriendlyName);
    if (device.prior_name.empty()) device.prior_name = property(selected,DEVPKEY_Device_DeviceDesc);
    if (best.size() >= 21) device.prior_id = best.substr(8,4) + L":" + best.substr(17,4);
    device.prior_seen = local_date(observations[*best_index].last_seen);
    // The product name of a USB mass storage device lives on its disk child.
    for (auto& instance : instance_list(L"USBSTOR",0)) {
        DEVINST child = 0;
        if (CM_Locate_DevNodeW(&child,instance.data(),CM_LOCATE_DEVNODE_PHANTOM) != CR_SUCCESS ||
            !same_hub(property(child,DEVPKEY_Device_Parent),best)) continue;
        auto name = property(child,DEVPKEY_Device_FriendlyName);
        if (!name.empty()) { device.prior_name = std::move(name); break; }
    }
    if (device.prior_name.empty()) device.prior_name = L"USB device";
}

}

std::vector<Device> inventory(bool include_past_faults) {
    std::vector<Device> devices;
    std::optional<std::vector<std::wstring>> history;
    auto present = instance_list(L"USB",CM_GETIDLIST_FILTER_PRESENT);
    if (include_past_faults) {
        history = instance_list(L"USB",0);
        for (const auto& instance : *history) {
            if (instance.starts_with(L"USB\\VID_0000&PID_") && std::ranges::find(present,instance) == present.end())
                present.push_back(instance);
        }
    }
    for (auto& instance : present) {
        if (!instance.starts_with(L"USB\\VID_") || instance.find(L"&MI_") != std::wstring::npos) continue;
        DEVINST node = 0;
        auto flags = include_past_faults ? CM_LOCATE_DEVNODE_PHANTOM : CM_LOCATE_DEVNODE_NORMAL;
        if (CM_Locate_DevNodeW(&node,instance.data(),flags) != CR_SUCCESS) continue;
        const auto port = number(node,DEVPKEY_Device_Address).value_or(0);
        if (!port) continue;
        auto parent = property(node,DEVPKEY_Device_Parent);
        if (!parent.starts_with(L"USB\\")) continue;
        std::optional<Connector> connector_info;
        auto device = inspect(node,instance,parent,port,connector_info);
        if (device.unidentified) {
            if (!history) history = instance_list(L"USB",0);
            find_history(device,node,parent,port,connector_info,*history);
        }
        devices.push_back(std::move(device));
    }
    std::ranges::sort(devices,[](const Device& a, const Device& b) { return a.location < b.location; });
    return devices;
}

}
