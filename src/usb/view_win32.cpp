// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#define NOMINMAX
#define UNICODE
#include "windows.hpp"
#include "presentation.hpp"
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <algorithm>
#include <array>

namespace {
using namespace kw::usb;
constexpr COLORREF canvas = RGB(12,19,28), card = RGB(22,33,46), plot = RGB(15,24,35);
constexpr COLORREF primary = RGB(235,243,252), secondary = RGB(160,180,199);
constexpr COLORREF rule = RGB(44,62,80), rx = RGB(105,207,255), tx = RGB(119,237,190), alert = RGB(255,186,127);
constexpr int header = 108, row_height = 110, spacing = 8, margin = 20, detail_height = 100;
constexpr int elevate_command = 1, refresh_command = 2;
constexpr std::array captions{L"Graph",L"Device",L"Location",L"Device max",L"Port",L"Link",L"Link use",L"Receive",L"Send"};
constexpr std::array sort_columns{SortColumn::graph,SortColumn::device,SortColumn::location,
    SortColumn::device_max,SortColumn::port,SortColumn::link,SortColumn::use,SortColumn::receive,SortColumn::send};

struct Monitor {
    WindowsMonitor usb;
    TableSort sort;
    std::vector<size_t> order;
    int scroll = 0, selected = -1;
    bool rebuilding = false;
    HFONT title = nullptr, body = nullptr, strong = nullptr, caption = nullptr;
    HWND elevate = nullptr, refresh = nullptr, table = nullptr;

    ~Monitor() {
        for (auto face : {title,body,strong,caption}) if (face) DeleteObject(face);
    }
};

HFONT font(int pixels, int weight) {
    return CreateFontW(-pixels,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
}

void fill(HDC dc, RECT rect, COLORREF color) {
    auto brush = CreateSolidBrush(color);
    FillRect(dc,&rect,brush);
    DeleteObject(brush);
}

void text(HDC dc, HFONT font_handle, COLORREF color, const std::wstring& value, RECT rect, UINT flags = DT_LEFT) {
    auto original = SelectObject(dc,font_handle);
    SetTextColor(dc,color);
    DrawTextW(dc,value.c_str(),static_cast<int>(value.size()),&rect,
              flags|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    SelectObject(dc,original);
}

int table_height(const RECT& client) {
    return std::clamp((static_cast<int>(client.bottom)-header)/2,145,285);
}

void table_rates(const Monitor& monitor) {
    for (size_t i = 0; i < monitor.order.size(); ++i) {
        const auto& row = monitor.usb.model().rows()[monitor.order[i]];
        const auto& history = row.history;
        const auto sample = history.empty() ? std::nullopt : history.back();
        auto received = sample ? format_rate(sample->rx) : std::wstring(L"—");
        auto sent = sample ? format_rate(sample->tx) : std::wstring(L"—");
        auto use = format_link_use(row.device.link,sample);
        ListView_SetItemText(monitor.table,static_cast<int>(i),6,use.data());
        ListView_SetItemText(monitor.table,static_cast<int>(i),7,received.data());
        ListView_SetItemText(monitor.table,static_cast<int>(i),8,sent.data());
    }
}

void populate_table(Monitor& monitor, const std::wstring& previous) {
    monitor.rebuilding = true;
    SendMessageW(monitor.table,WM_SETREDRAW,FALSE,0);
    ListView_DeleteAllItems(monitor.table);
    monitor.selected = -1;
    int first_unknown = -1;
    monitor.order = row_order(monitor.usb.model().rows(),monitor.sort);
    for (size_t i = 0; i < monitor.order.size(); ++i) {
        const auto index = static_cast<int>(i);
        const auto model_index = static_cast<int>(monitor.order[i]);
        const auto& row = monitor.usb.model().rows()[model_index];
        auto& device = row.device;
        const std::wstring name = device.name.empty() ? L"USB device" : device.name;
        std::array<std::wstring,5> cells{name,device.path,device.capability,device.port,device.speed};
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = index;
        wchar_t empty[] = L"";
        item.pszText = empty;
        ListView_InsertItem(monitor.table,&item);
        for (int col = 0; col < static_cast<int>(cells.size()); ++col)
            ListView_SetItemText(monitor.table,index,col+1,cells[col].data());
        ListView_SetCheckState(monitor.table,index,row.graph);
        if (device.instance == previous) monitor.selected = model_index;
        if (device.unidentified && first_unknown < 0) first_unknown = model_index;
    }
    if (monitor.selected < 0) monitor.selected = first_unknown;
    if (monitor.selected >= 0) {
        const auto visual = static_cast<int>(std::ranges::find(monitor.order,static_cast<size_t>(monitor.selected))-monitor.order.begin());
        ListView_SetItemState(monitor.table,visual,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        ListView_EnsureVisible(monitor.table,visual,FALSE);
    }
    table_rates(monitor);
    SendMessageW(monitor.table,WM_SETREDRAW,TRUE,0);
    InvalidateRect(monitor.table,nullptr,TRUE);
    monitor.rebuilding = false;
}

void chart(HDC dc, const Monitor& monitor, const Row& row, RECT area) {
    fill(dc,area,plot);
    const int w = area.right-area.left, h = area.bottom-area.top;
    if (w <= 4 || h <= 4) return;
    const bool available = std::ranges::any_of(row.history,[](const auto& sample) { return sample.has_value(); });
    if (!available) {
        const auto label = row.previous.has_value() ? L"Sampling USB traffic…" : L"Transfer data unavailable";
        text(dc,monitor.caption,secondary,label,area,DT_CENTER);
        return;
    }
    for (int i=1; i<4; ++i) {
        LONG y = area.top + h*i/4;
        fill(dc,{area.left+1,y,area.right-1,y+1},rule);
    }
    const double peak = graph_scale(row);
    for (const bool receive : {true,false}) {
        auto pen = CreatePen(PS_SOLID,2,receive ? rx : tx);
        auto original = SelectObject(dc,pen);
        bool joined = false;
        constexpr int slots = static_cast<int>(MonitorModel::history_length);
        int x = slots-static_cast<int>(row.history.size());
        for (const auto& sample : row.history) {
            const int px = area.left+2 + x++*(w-5)/(slots-1);
            if (!sample) { joined = false; continue; }
            const double value = receive ? sample->rx : sample->tx;
            const int py = area.bottom-3-static_cast<int>((h-6)*value/peak);
            if (joined) LineTo(dc,px,py);
            else MoveToEx(dc,px,py,nullptr);
            joined = true;
        }
        SelectObject(dc,original);
        DeleteObject(pen);
    }
    text(dc,monitor.caption,secondary,L"Scale "+format_rate(peak),
         {area.left,area.bottom+1,area.right,area.bottom+17},DT_RIGHT);
}

void paint(HWND window, const Monitor& monitor) {
    PAINTSTRUCT drawing{};
    auto screen = BeginPaint(window,&drawing);
    RECT client{};
    GetClientRect(window,&client);
    HDC dc = screen;
    auto buffer = BeginBufferedPaint(screen,&client,BPBF_COMPATIBLEBITMAP,nullptr,&dc);
    if (!buffer) dc = screen;
    SetBkMode(dc,TRANSPARENT);
    fill(dc,client,canvas);
    text(dc,monitor.title,primary,L"USB Monitor",{margin,15,client.right-230,53});
    const auto n = monitor.usb.model().rows().size();
    const auto count = std::to_wstring(n) + (n==1 ? L" connected USB device" : L" connected USB devices");
    text(dc,monitor.body,secondary,count,{margin,53,client.right-margin,78});
    auto status = monitor.usb.status();
    auto mapped = std::ranges::count_if(monitor.usb.model().rows(),[](const Row& row) { return row.previous.has_value(); });
    std::wstring details = L"Link use compares payload to negotiated speed  ·  Live counters for " + std::to_wstring(mapped) + L" of " + std::to_wstring(n);
    if (status == ERROR_ACCESS_DENIED) details = L"Enable traffic as administrator to see live transfer rates.";
    else if (status) details = L"USB traffic tracing unavailable (Windows error " + std::to_wstring(status) + L").";
    else if (monitor.usb.model().lost_events()) details = L"Windows dropped some trace events. Gaps mark incomplete samples.";
    text(dc,monitor.caption,status || monitor.usb.model().lost_events() ? alert : secondary,details,{margin,79,client.right-margin,102});
    const int bottom = header+table_height(client);
    if (monitor.selected >= 0 && static_cast<size_t>(monitor.selected) < monitor.usb.model().rows().size()) {
        const auto& selected = monitor.usb.model().rows()[static_cast<size_t>(monitor.selected)].device;
        auto lines = socket_details(selected);
        std::wstring connector = L"Connector: ";
        connector += connector_label(selected.connector);
        lines[0] = lines[0].empty() ? connector : connector + L"  ·  " + lines[0];
        text(dc,monitor.caption,secondary,lines[0],{margin,bottom+6,client.right-margin,bottom+26});
        text(dc,monitor.body,alert,lines[1],{margin,bottom+28,client.right-margin,bottom+50});
        text(dc,monitor.caption,secondary,lines[2],{margin,bottom+51,client.right-margin,bottom+72});
        text(dc,monitor.caption,secondary,power_details(selected),{margin,bottom+73,client.right-margin,bottom+94});
    }
    const int graphs = bottom+detail_height;
    fill(dc,{margin,graphs-1,client.right-margin,graphs},rule);
    const auto saved = SaveDC(dc);
    IntersectClipRect(dc,0,graphs,client.right,client.bottom);
    const int content = client.right-2*margin;
    int graph_index = 0;
    for (const auto& row : monitor.usb.model().rows()) {
        if (!row.graph) continue;
        const int y = graphs+spacing+graph_index++*(row_height+spacing)-monitor.scroll;
        if (y+row_height < graphs || y >= client.bottom) continue;
        const auto& device = row.device;
        const int left = margin+15;
        const int graph_left = margin+content*44/100;
        const int graph_right = client.right-margin-15;
        fill(dc,{margin,y,client.right-margin,y+row_height},card);
        text(dc,monitor.strong,primary,device.name.empty()?L"USB device":device.name,{left,y+9,graph_left-10,y+35});
        text(dc,monitor.caption,device.failed?alert:secondary,device.id+L"  ·  "+device.path,{left,y+37,graph_left-10,y+58});
        const auto sample = row.history.empty() ? std::nullopt : row.history.back();
        const int middle = graph_left+(graph_right-graph_left)/2;
        text(dc,monitor.caption,rx,L"RX  "+(sample?format_rate(sample->rx):L"—"),{graph_left,y+9,middle,y+32});
        text(dc,monitor.caption,tx,L"TX  "+(sample?format_rate(sample->tx):L"—"),{middle,y+9,graph_right,y+32},DT_RIGHT);
        chart(dc,monitor,row,{graph_left,y+32,graph_right,y+90});
    }
    if (!graph_index)
        text(dc,monitor.body,secondary,L"Tick devices in the table to show their graphs.",{margin,graphs+12,client.right-margin,graphs+46});
    RestoreDC(dc,saved);
    if (buffer) EndBufferedPaint(buffer,TRUE);
    EndPaint(window,&drawing);
}

void scroll_to(HWND window, Monitor& monitor, int offset) {
    RECT client{};
    GetClientRect(window,&client);
    const int page = std::max(1,static_cast<int>(client.bottom)-header-table_height(client)-detail_height);
    SCROLLINFO scrollbar{sizeof(SCROLLINFO),SIF_RANGE|SIF_PAGE|SIF_POS};
    const auto graphs = std::ranges::count_if(monitor.usb.model().rows(),[](const Row& row) { return row.graph; });
    scrollbar.nMax = static_cast<int>(graphs)*(row_height+spacing)+spacing;
    scrollbar.nPage = static_cast<UINT>(page);
    monitor.scroll = std::clamp(offset,0,std::max(0,scrollbar.nMax-page+1));
    scrollbar.nPos = monitor.scroll;
    SetScrollInfo(window,SB_VERT,&scrollbar,TRUE);
    InvalidateRect(window,nullptr,FALSE);
}

std::wstring selected_instance(const Monitor& monitor) {
    return monitor.selected >= 0 ? monitor.usb.model().rows()[static_cast<size_t>(monitor.selected)].device.instance : std::wstring{};
}

void refresh(HWND window, Monitor& monitor) {
    const auto previous = selected_instance(monitor);
    monitor.usb.refresh();
    populate_table(monitor,previous);
    ShowWindow(monitor.elevate,monitor.usb.status()==ERROR_ACCESS_DENIED ? SW_SHOW : SW_HIDE);
    scroll_to(window,monitor,monitor.scroll);
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    if (message == WM_GETMINMAXINFO) {
        reinterpret_cast<MINMAXINFO*>(lparam)->ptMinTrackSize = {870,440};
        return 0;
    }
    auto* owner = reinterpret_cast<Monitor*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (!owner) return DefWindowProcW(window,message,wparam,lparam);
    auto& monitor = *owner;
    switch (message) {
    case WM_CREATE: {
        monitor.title = font(29,FW_SEMIBOLD);
        monitor.strong = font(16,FW_SEMIBOLD);
        monitor.body = font(15,FW_NORMAL);
        monitor.caption = font(13,FW_NORMAL);
        monitor.refresh = CreateWindowW(L"BUTTON",L"Refresh",WS_CHILD|WS_VISIBLE|WS_TABSTOP,
            0,0,0,0,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(refresh_command)),nullptr,nullptr);
        monitor.elevate = CreateWindowW(L"BUTTON",L"Enable traffic",WS_CHILD|WS_TABSTOP,
            0,0,0,0,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(elevate_command)),nullptr,nullptr);
        monitor.table = CreateWindowW(WC_LISTVIEWW,L"Connected USB devices",WS_CHILD|WS_VISIBLE|WS_TABSTOP|
            LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,0,0,0,0,window,nullptr,nullptr,nullptr);
        ListView_SetExtendedListViewStyle(monitor.table,LVS_EX_CHECKBOXES|LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        ListView_SetBkColor(monitor.table,card);
        ListView_SetTextBkColor(monitor.table,card);
        ListView_SetTextColor(monitor.table,primary);
        for (int index=0; index<static_cast<int>(captions.size()); ++index) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT;
            column.pszText = const_cast<wchar_t*>(captions[index]);
            ListView_InsertColumn(monitor.table,index,&column);
        }
        SendMessageW(monitor.table,WM_SETFONT,reinterpret_cast<WPARAM>(monitor.caption),TRUE);
        for (auto button : {monitor.refresh,monitor.elevate})
            SendMessageW(button,WM_SETFONT,reinterpret_cast<WPARAM>(monitor.body),TRUE);
        refresh(window,monitor);
        SetTimer(window,1,1000,nullptr);
        return 0;
    }
    case WM_SIZE: {
        const int width = LOWORD(lparam);
        MoveWindow(monitor.refresh,width-margin-82,22,82,30,TRUE);
        MoveWindow(monitor.elevate,width-margin-209,22,118,30,TRUE);
        RECT client{};
        GetClientRect(window,&client);
        const int table_width = width-2*margin;
        MoveWindow(monitor.table,margin,header,table_width,table_height(client),TRUE);
        const std::array<int,9> widths{54,std::max(145,table_width-669),135,100,76,78,76,66,66};
        for (int i=0; i<static_cast<int>(widths.size()); ++i) ListView_SetColumnWidth(monitor.table,i,widths[i]);
        scroll_to(window,monitor,monitor.scroll);
        return 0;
    }
    case WM_DEVICECHANGE:
        SetTimer(window,2,700,nullptr);
        return 0;
    case WM_TIMER:
        if (wparam==1) {
            monitor.usb.sample();
            if ((monitor.sort.column == SortColumn::use || monitor.sort.column == SortColumn::receive ||
                 monitor.sort.column == SortColumn::send) && monitor.order != row_order(monitor.usb.model().rows(),monitor.sort))
                populate_table(monitor,selected_instance(monitor));
            else table_rates(monitor);
            InvalidateRect(window,nullptr,FALSE);
        }
        else if (wparam==2) { KillTimer(window,2); refresh(window,monitor); }
        return 0;
    case WM_NOTIFY: {
        const auto* event = reinterpret_cast<NMLISTVIEW*>(lparam);
        if (monitor.rebuilding || event->hdr.hwndFrom != monitor.table) break;
        if (event->hdr.code == LVN_COLUMNCLICK && event->iSubItem >= 0 &&
            static_cast<size_t>(event->iSubItem) < sort_columns.size()) {
            select_sort(monitor.sort,sort_columns[event->iSubItem]);
            for (int i = 0; i < static_cast<int>(sort_columns.size()); ++i) {
                std::wstring caption = captions[i];
                if (sort_columns[i] == monitor.sort.column)
                    caption += monitor.sort.descending ? L" ↓" : L" ↑";
                LVCOLUMNW column{};
                column.mask = LVCF_TEXT;
                column.pszText = caption.data();
                ListView_SetColumn(monitor.table,i,&column);
            }
            populate_table(monitor,selected_instance(monitor));
            InvalidateRect(window,nullptr,FALSE);
            return 0;
        }
        if (event->hdr.code != LVN_ITEMCHANGED || event->iItem < 0 ||
            static_cast<size_t>(event->iItem) >= monitor.order.size()) break;
        const auto model_index = static_cast<int>(monitor.order[event->iItem]);
        if (event->uNewState & LVIS_SELECTED) monitor.selected = model_index;
        else if (monitor.selected == model_index) monitor.selected = -1;
        if ((event->uNewState ^ event->uOldState) & LVIS_STATEIMAGEMASK) {
            monitor.usb.model().set_graph(model_index,ListView_GetCheckState(monitor.table,event->iItem) != FALSE);
            if (monitor.sort.column == SortColumn::graph) populate_table(monitor,selected_instance(monitor));
            scroll_to(window,monitor,monitor.scroll);
        } else InvalidateRect(window,nullptr,FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL:
        scroll_to(window,monitor,monitor.scroll-GET_WHEEL_DELTA_WPARAM(wparam)*row_height/WHEEL_DELTA);
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO info{sizeof(info),SIF_PAGE|SIF_TRACKPOS};
        GetScrollInfo(window,SB_VERT,&info);
        int target = monitor.scroll;
        switch (LOWORD(wparam)) {
        case SB_THUMBTRACK: case SB_THUMBPOSITION: target = info.nTrackPos; break;
        case SB_LINEUP: target -= 34; break;
        case SB_LINEDOWN: target += 34; break;
        case SB_PAGEUP: target -= static_cast<int>(info.nPage); break;
        case SB_PAGEDOWN: target += static_cast<int>(info.nPage); break;
        default: return 0;
        }
        scroll_to(window,monitor,target);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wparam)==refresh_command) refresh(window,monitor);
        else if (LOWORD(wparam)==elevate_command) {
            std::wstring exe(32768,L'\0');
            const auto size = GetModuleFileNameW(nullptr,exe.data(),static_cast<DWORD>(exe.size()));
            if (size && size < exe.size() &&
                reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"runas",exe.c_str(),nullptr,nullptr,SW_SHOWNORMAL)) > 32)
                DestroyWindow(window);
        }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(window,monitor); return 0;
    case WM_DESTROY:
        KillTimer(window,1);
        KillTimer(window,2);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window,message,wparam,lparam);
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 1;
    Monitor monitor;
    constexpr auto window_class = L"UsbMonitorWin32";
    WNDCLASSW definition{};
    definition.style = CS_HREDRAW|CS_VREDRAW;
    definition.lpfnWndProc = window_proc;
    definition.hInstance = instance;
    definition.hCursor = LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    definition.lpszClassName = window_class;
    if (!RegisterClassW(&definition)) return 1;
    BufferedPaintInit();
    auto window = CreateWindowExW(0,window_class,L"USB Monitor",WS_OVERLAPPEDWINDOW|WS_VSCROLL,
        CW_USEDEFAULT,CW_USEDEFAULT,1080,780,nullptr,nullptr,instance,&monitor);
    if (!window) { BufferedPaintUnInit(); return 1; }
    ShowWindow(window,show);
    MSG event{};
    while (GetMessageW(&event,nullptr,0,0) > 0) {
        TranslateMessage(&event);
        DispatchMessageW(&event);
    }
    BufferedPaintUnInit();
    return 0;
}
