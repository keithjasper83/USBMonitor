// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "console_win.hpp"
#include "frontends.hpp"
#include "windows.hpp"
#include <algorithm>
#include <array>
#include <chrono>

namespace {
using namespace kw::usb;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

class Terminal {
public:
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);

    bool enter() {
        if (!GetConsoleMode(input,&input_mode_) || !GetConsoleMode(output,&output_mode_)) return false;
        output_changed_ = SetConsoleMode(output,output_mode_|ENABLE_PROCESSED_OUTPUT|ENABLE_VIRTUAL_TERMINAL_PROCESSING) != FALSE;
        if (!output_changed_) return false;
        auto mode = (input_mode_|ENABLE_EXTENDED_FLAGS|ENABLE_WINDOW_INPUT) &
            ~(ENABLE_PROCESSED_INPUT|ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_QUICK_EDIT_MODE|ENABLE_MOUSE_INPUT|ENABLE_VIRTUAL_TERMINAL_INPUT);
        input_changed_ = SetConsoleMode(input,mode) != FALSE;
        if (!input_changed_) return false;
        screen_active_ = write_console(output,L"\x1b[?1049h\x1b[?25l");
        return screen_active_;
    }

    ~Terminal() {
        if (screen_active_) write_console(output,L"\x1b[?25h\x1b[?1049l");
        if (input_changed_) SetConsoleMode(input,input_mode_);
        if (output_changed_) SetConsoleMode(output,output_mode_);
    }
private:
    DWORD input_mode_ = 0, output_mode_ = 0;
    bool input_changed_ = false, output_changed_ = false, screen_active_ = false;
};

std::wstring column(std::wstring_view text, size_t width, bool right_aligned = false) {
    std::wstring padded(text.substr(0,width));
    // Avoid emitting half of a UTF-16 surrogate pair at the edge of the terminal.
    if (!padded.empty() && padded.back() >= 0xd800 && padded.back() <= 0xdbff) padded.pop_back();
    for (auto& ch : padded) if (ch < L' ' || (ch >= 0x7f && ch <= 0x9f)) ch = L' ';
    if (right_aligned) padded.insert(0,width-padded.size(),L' ');
    else padded.resize(width,L' ');
    return padded;
}

class Table {
public:
    explicit Table(size_t width) : widths_{0,13,width >= 105 ? 19u : 0u,12,9,11,11} {
        for (const auto cell_width : widths_) if (cell_width) width -= cell_width+1;
        widths_[0] = width-2;
    }

    std::wstring row(const std::array<std::wstring_view,7>& cells) const {
        std::wstring line(1,L'│');
        for (size_t i = 0; i < widths_.size(); ++i) {
            if (!widths_[i]) continue;
            const bool number = i >= 4;
            if (!number) line += L' ';
            line += column(cells[i],widths_[i]-1,number);
            if (number) line += L' ';
            line += L'│';
        }
        return line;
    }

    std::wstring rule(wchar_t left, wchar_t joint, wchar_t right) const {
        std::wstring line(1,left);
        for (const auto cell_width : widths_) {
            if (!cell_width) continue;
            line.append(cell_width,L'─');
            line += joint;
        }
        line.back() = right;
        return line;
    }

private:
    std::array<size_t,7> widths_;
};

std::wstring chart(const Row& row, size_t width, double scale, bool receive) {
    constexpr std::wstring_view bars = L"·▁▂▃▄▅▆▇█";
    const auto count = std::min(width,row.history.size());
    std::wstring spark(width-count,L' ');
    for (auto i = row.history.size()-count; i < row.history.size(); ++i) {
        const auto& rate = row.history[i];
        if (!rate) { spark += L' '; continue; }
        const auto value = receive ? rate->rx : rate->tx;
        const auto index = value > 0 ? std::max<size_t>(1,static_cast<size_t>(8*value/scale)) : 0;
        spark += bars[index];
    }
    return spark;
}

struct View {
    size_t selected = 0;
    size_t first_graph = 0;
    bool details = false;
    TableSort sort;
};

struct TuiColumn { SortColumn key; std::wstring_view caption; };
constexpr std::array columns{
    TuiColumn{SortColumn::device,L"Device"}, TuiColumn{SortColumn::connector,L"Est. port"},
    TuiColumn{SortColumn::location,L"Location"}, TuiColumn{SortColumn::link,L"Link"},
    TuiColumn{SortColumn::use,L"Use"}, TuiColumn{SortColumn::receive,L"Receive"},
    TuiColumn{SortColumn::send,L"Send"}
};

using Lines = std::vector<std::wstring>;

struct Frame {
    Lines lines{L"USB Monitor"};
    std::optional<size_t> selected_line;
};

void append_details(Lines& lines, const std::vector<Row>& rows, size_t index) {
    if (rows.empty()) { lines.emplace_back(L"No connected device selected."); return; }
    const auto& device = rows[index].device;
    lines.push_back(device.name);
    lines.push_back(L"Location: " + device.path);
    lines.push_back(std::wstring(L"Est. port type: ") + connector_label(device.connector));
    lines.push_back(L"Device max: " + device.capability + L"  |  Port speed: " + device.port + L"  |  Link: " + device.speed);
    lines.push_back(power_details(device));
    for (const auto& line : socket_details(device)) if (!line.empty()) lines.push_back(line);
    if (device.prior_name.empty() && !device.unidentified) lines.emplace_back(L"No recorded socket history for this device.");
}

std::vector<size_t> graphed_rows(const std::vector<Row>& rows) {
    std::vector<size_t> graphed;
    for (size_t i = 0; i < rows.size(); ++i) if (rows[i].graph) graphed.push_back(i);
    return graphed;
}

Frame render(const WindowsMonitor& monitor, const View& view, size_t width, size_t height) {
    Frame frame;
    auto& lines = frame.lines;
    if (width < 76 || height < 9) {
        lines.emplace_back(L"Enlarge the terminal. Q to quit.");
        return frame;
    }
    const auto& rows = monitor.model().rows();
    if (view.details) {
        lines.emplace_back(L"Port details and history  |  Enter/Esc: back  Q: quit");
        lines.emplace_back(width,L'─');
        append_details(lines,rows,view.selected);
        return frame;
    }
    lines.emplace_back(L"↑↓ select  ←→ sort  S flip  Space graph  Enter details  R refresh  Q quit");
    auto status = std::to_wstring(rows.size()) + L" USB devices";
    for (const auto& column : columns)
        if (column.key == view.sort.column)
            status += L"  |  Sort: " + std::wstring(column.caption) + (view.sort.descending ? L" ↓" : L" ↑");
    if (monitor.status()) status += L"  |  " + traffic_error(monitor.status());
    else if (monitor.model().lost_events()) status += L"  |  Windows dropped trace events";
    lines.push_back(std::move(status));

    const auto graphed = graphed_rows(rows);
    const Table table(width);
    constexpr size_t graph_height = 4; // Section heading and one three-line graph.
    // Keep room for a selected row and its graph in a shallow terminal.
    const bool boxed = graphed.empty() || height >= lines.size()+5+graph_height;
    if (boxed) lines.push_back(table.rule(L'┌',L'┬',L'┐'));
    std::array<std::wstring,columns.size()> captions;
    std::array<std::wstring_view,columns.size()> header;
    for (size_t i = 0; i < columns.size(); ++i) {
        captions[i] = columns[i].caption;
        if (columns[i].key == view.sort.column) captions[i] += view.sort.descending ? L" ↓" : L" ↑";
        header[i] = captions[i];
    }
    lines.push_back(table.row(header));
    if (boxed || height > lines.size()+1+graph_height)
        lines.push_back(table.rule(L'├',L'┼',L'┤'));
    if (rows.empty()) {
        lines.push_back(table.rule(L'└',L'┴',L'┘'));
        lines.emplace_back(L"No USB devices found. R: refresh");
        return frame;
    }
    const auto table_space = height-lines.size()-static_cast<size_t>(boxed);
    const auto table_rows = std::min(rows.size(),graphed.empty() ? table_space :
        std::max<size_t>(1,(table_space-graph_height)/2));
    const auto order = row_order(rows,view.sort);
    const auto selected_position = static_cast<size_t>(std::ranges::find(order,view.selected)-order.begin());
    const auto first = selected_position >= table_rows ? selected_position-table_rows+1 : 0;
    for (auto i = first; i < std::min(rows.size(),first+table_rows); ++i) {
        const auto& row = rows[order[i]];
        const auto rate = latest_rate(row);
        const auto selected = order[i] == view.selected;
        if (selected) frame.selected_line = lines.size();
        const auto name = std::wstring(selected ? L">" : L" ") + (row.graph ? L"[x] " : L"[ ] ") + row.device.name;
        lines.push_back(table.row({name,connector_label(row.device.connector),row.device.path,
                                   row.device.speed,format_link_use(row.device.link,rate),
                                   rate ? format_rate(rate->rx) : L"—",rate ? format_rate(rate->tx) : L"—"}));
    }
    if (boxed) lines.push_back(table.rule(L'└',L'┴',L'┘'));
    if (graphed.empty()) return frame;
    const auto graph_start = std::min(view.first_graph,graphed.size()-1);
    constexpr std::wstring_view heading = L"── Traffic  |  [ / ]: scroll graphs ";
    lines.push_back(std::wstring(heading) + std::wstring(width-heading.size(),L'─'));
    for (auto i = graph_start; i < graphed.size() && lines.size()+3 <= height; ++i) {
        const auto& row = rows[graphed[i]];
        const auto scale = graph_scale(row);
        lines.push_back(row.device.name + L"  |  Scale " + format_rate(scale));
        lines.push_back(L"RX " + chart(row,std::min<size_t>(width-3,MonitorModel::history_length),scale,true));
        lines.push_back(L"TX " + chart(row,std::min<size_t>(width-3,MonitorModel::history_length),scale,false));
    }
    return frame;
}

bool paint(const Terminal& terminal, const WindowsMonitor& monitor, const View& view) {
    CONSOLE_SCREEN_BUFFER_INFO size{};
    if (!GetConsoleScreenBufferInfo(terminal.output,&size)) return false;
    const auto width = static_cast<size_t>(std::max(1,size.srWindow.Right-size.srWindow.Left));
    const auto height = static_cast<size_t>(std::max(1,size.srWindow.Bottom-size.srWindow.Top));
    const auto view_frame = render(monitor,view,width,height);
    std::wstring frame = L"\x1b[H";
    for (size_t i = 0; i < std::min(height,view_frame.lines.size()); ++i) {
        const bool selected = view_frame.selected_line == i;
        // Reverse the terminal's own colors to keep the selection visible on either theme.
        if (selected) frame += L"\x1b[7m";
        frame += column(view_frame.lines[i],width);
        if (selected) frame += L"\x1b[27m";
        frame += L"\x1b[K\r\n";
    }
    frame += L"\x1b[J";
    return write_console(terminal.output,frame);
}

void refresh(WindowsMonitor& monitor, View& view) {
    const auto& rows = monitor.model().rows();
    const auto previous = rows.empty() ? std::wstring{} : rows[view.selected].device.instance;
    monitor.refresh();
    const auto selected = std::ranges::find_if(rows,[&](const Row& row) { return row.device.instance == previous; });
    view.selected = selected == rows.end() ? 0 : static_cast<size_t>(selected-rows.begin());
    view.first_graph = 0;
}

bool handle_key(const KEY_EVENT_RECORD& key, const Terminal& terminal, WindowsMonitor& monitor, View& view) {
    const auto code = key.wVirtualKeyCode;
    const auto ch = key.uChar.UnicodeChar;
    if (code == 'Q' || ch == 3 || (code == VK_ESCAPE && !view.details)) return false;
    if (code == VK_ESCAPE || code == VK_RETURN) view.details = !view.details;
    if (code == 'R') refresh(monitor,view);
    const auto& rows = monitor.model().rows();
    if (view.details || rows.empty()) return true;
    if (code == VK_LEFT || code == VK_RIGHT) {
        CONSOLE_SCREEN_BUFFER_INFO size{};
        const auto wide = GetConsoleScreenBufferInfo(terminal.output,&size) &&
                          size.srWindow.Right-size.srWindow.Left >= 105;
        std::vector<SortColumn> visible;
        for (const auto& column : columns)
            if (wide || column.key != SortColumn::location) visible.push_back(column.key);
        const auto current = std::ranges::find(visible,view.sort.column);
        const auto step = code == VK_RIGHT ? size_t{1} : visible.size()-1;
        const auto next = current == visible.end() ? (code == VK_RIGHT ? 0 : visible.size()-1) :
            (static_cast<size_t>(current-visible.begin())+step) % visible.size();
        select_sort(view.sort,visible[next]);
    }
    if (code == 'S') select_sort(view.sort,view.sort.column == SortColumn::inventory ? SortColumn::device : view.sort.column);
    if (code == VK_UP || code == VK_DOWN || code == VK_HOME || code == VK_END) {
        const auto order = row_order(rows,view.sort);
        auto selected = std::ranges::find(order,view.selected);
        if (code == VK_UP && selected != order.begin()) --selected;
        if (code == VK_DOWN && selected+1 != order.end()) ++selected;
        if (code == VK_HOME) selected = order.begin();
        if (code == VK_END) selected = order.end()-1;
        view.selected = *selected;
    }
    if (code == VK_SPACE) {
        const auto enabled = !rows[view.selected].graph;
        monitor.model().set_graph(view.selected,enabled);
        const auto graphs = graphed_rows(rows);
        const auto added = std::ranges::find(graphs,view.selected);
        if (enabled) view.first_graph = static_cast<size_t>(added-graphs.begin());
        else if (view.first_graph >= graphs.size()) view.first_graph = graphs.empty() ? 0 : graphs.size()-1;
    }
    if (ch == L'[' && view.first_graph > 0) --view.first_graph;
    if (ch == L']' && view.first_graph+1 < graphed_rows(rows).size()) ++view.first_graph;
    return true;
}

int run(const Terminal& terminal) {
    WindowsMonitor monitor;
    View view;
    refresh(monitor,view);
    auto next_sample = Clock::now()+1s;
    if (!paint(terminal,monitor,view)) return 1;
    for (;;) {
        const auto wait = std::max(0ms,std::chrono::ceil<std::chrono::milliseconds>(next_sample-Clock::now()));
        const auto ready = WaitForSingleObject(terminal.input,static_cast<DWORD>(wait.count()));
        bool redraw = false;
        if (ready == WAIT_OBJECT_0) {
            INPUT_RECORD event{};
            DWORD read = 0;
            if (!ReadConsoleInputW(terminal.input,&event,1,&read)) return 1;
            redraw = event.EventType == WINDOW_BUFFER_SIZE_EVENT;
            if (event.EventType == KEY_EVENT && event.Event.KeyEvent.bKeyDown) {
                if (!handle_key(event.Event.KeyEvent,terminal,monitor,view)) return 0;
                redraw = true;
            }
        } else if (ready != WAIT_TIMEOUT) return 1;
        if (Clock::now() >= next_sample) {
            monitor.sample();
            next_sample = Clock::now()+1s;
            redraw = true;
        }
        if (redraw && !paint(terminal,monitor,view)) return 1;
    }
}
}

int kw::usb::run_tui(std::span<wchar_t*> arguments) {
    if (arguments.size() == 1 && std::wstring_view(arguments.front()) == L"--help") {
        return write_console(GetStdHandle(STD_OUTPUT_HANDLE),L"usb-monitor /TUI\n"
            L"Use an interactive Windows terminal. Left/Right chooses a sort column, S flips direction.\n"
            L"Q quits, Enter opens details and Space toggles a graph.\n") ? 0 : 1;
    }
    if (!arguments.empty()) {
        write_console(GetStdHandle(STD_ERROR_HANDLE),L"Usage: usb-monitor /TUI\n");
        return 2;
    }
    Terminal terminal;
    if (!terminal.enter()) {
        write_console(GetStdHandle(STD_ERROR_HANDLE),L"The USB TUI needs an interactive Windows terminal. Use the CLI for redirection.\n");
        return 1;
    }
    return run(terminal);
}
