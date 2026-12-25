// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#define NOMINMAX
#include "frontends.hpp"
#include "presentation.hpp"
#include "windows.hpp"
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <microsoft.ui.xaml.window.h>
#undef GetCurrentTime
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Text.h>
#include <algorithm>
#include <memory>

namespace {
using namespace kw::usb;
namespace xaml = winrt::Microsoft::UI::Xaml;
namespace controls = xaml::Controls;
using Text = controls::TextBlock;

Text label(const std::wstring& text, double size = 13) {
    Text element;
    element.Text(winrt::hstring(text));
    element.FontSize(size);
    element.VerticalAlignment(xaml::VerticalAlignment::Center);
    element.TextTrimming(xaml::TextTrimming::CharacterEllipsis);
    return element;
}

Text heading(const std::wstring& text, double size = 20) {
    auto element = label(text, size);
    element.FontWeight({600});
    return element;
}

controls::Border card(const xaml::UIElement& content, xaml::Thickness padding) {
    auto surface = xaml::Markup::XamlReader::Load(LR"(
        <Border xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
                Background="{ThemeResource CardBackgroundFillColorDefaultBrush}"
                BorderBrush="{ThemeResource CardStrokeColorDefaultBrush}"
                BorderThickness="1" CornerRadius="8" />)").as<controls::Border>();
    surface.Padding(padding);
    surface.Child(content);
    return surface;
}

struct TableColumn { const wchar_t* caption; double width; SortColumn sort; };
constexpr std::array table_columns{
    TableColumn{L"Graph",62,SortColumn::graph}, TableColumn{L"Device",164,SortColumn::device},
    TableColumn{L"Link",84,SortColumn::link}, TableColumn{L"Bus max (mA)",105,SortColumn::bus_max},
    TableColumn{L"Power capability",127,SortColumn::power}, TableColumn{L"USB-C PD contract",124,SortColumn::pd},
    TableColumn{L"Location",125,SortColumn::location}, TableColumn{L"Est. port type",105,SortColumn::connector},
    TableColumn{L"Device max",124,SortColumn::device_max}, TableColumn{L"Port",79,SortColumn::port},
    TableColumn{L"Link use",84,SortColumn::use}, TableColumn{L"Receive",83,SortColumn::receive},
    TableColumn{L"Send",80,SortColumn::send}
};
constexpr double table_padding = 10;
constexpr double column_spacing = 6;

controls::Grid table_grid() {
    controls::Grid grid;
    grid.ColumnSpacing(column_spacing);
    for (size_t i = 0; i < table_columns.size(); ++i) {
        controls::ColumnDefinition column;
        column.Width(i == 1 ? xaml::GridLength{1,xaml::GridUnitType::Star} :
                              xaml::GridLength{table_columns[i].width,xaml::GridUnitType::Pixel});
        grid.ColumnDefinitions().Append(column);
    }
    grid.Padding({table_padding,0,table_padding,0});
    return grid;
}

void cell(const controls::Grid& grid, const xaml::FrameworkElement& element, int column) {
    controls::Grid::SetColumn(element,column);
    grid.Children().Append(element);
}

struct TableRate {
    Text usage, receive, send;
};
struct DisplayedGraph {
    size_t row;
    Text subtitle;
    controls::Canvas plot;
};

class MonitorWindow {
public:
    MonitorWindow() {
        window_.Title(L"USB Monitor");
        window_.SystemBackdrop(xaml::Media::MicaBackdrop{});
        auto title = controls::TitleBar{};
        title.Title(L"USB Monitor");

        controls::StackPanel content;
        content.Padding({24,16,24,24});
        content.Spacing(16);

        controls::Grid summary;
        controls::ColumnDefinition summary_text;
        summary_text.Width({1,xaml::GridUnitType::Star});
        summary.ColumnDefinitions().Append(summary_text);
        controls::ColumnDefinition actions;
        actions.Width({1,xaml::GridUnitType::Auto});
        summary.ColumnDefinitions().Append(actions);
        summary.ColumnSpacing(16);
        controls::StackPanel introduction;
        introduction.Spacing(4);
        introduction.Children().Append(heading(L"USB devices", 28));
        status_.TextWrapping(xaml::TextWrapping::Wrap);
        introduction.Children().Append(status_);
        cell(summary,introduction,0);
        controls::StackPanel toolbar;
        toolbar.Orientation(controls::Orientation::Horizontal);
        toolbar.VerticalAlignment(xaml::VerticalAlignment::Center);
        toolbar.Spacing(8);
        controls::Button refresh_button;
        refresh_button.Content(winrt::box_value(L"Refresh"));
        refresh_button.Click([this](auto&&,auto&&) { rebuild(); });
        toolbar.Children().Append(refresh_button);
        elevate_.Content(winrt::box_value(L"Enable traffic"));
        elevate_.Click([this](auto&&,auto&&) { elevate(); });
        toolbar.Children().Append(elevate_);
        cell(summary,toolbar,1);
        content.Children().Append(summary);

        controls::StackPanel table;
        double table_width = table_padding * 2 + column_spacing * (table_columns.size()-1);
        for (const auto& column : table_columns) table_width += column.width;
        table.MinWidth(table_width);
        auto headers = table_grid();
        headers.MinHeight(36);
        for (int i = 0; i < static_cast<int>(table_columns.size()); ++i) {
            auto& button = headers_[i];
            button.Content(winrt::box_value(table_columns[i].caption));
            button.FontSize(12);
            button.Padding({0,2,0,2});
            button.HorizontalAlignment(xaml::HorizontalAlignment::Stretch);
            button.HorizontalContentAlignment(xaml::HorizontalAlignment::Left);
            button.Click([this,i](auto&&,auto&&) { sort_by(table_columns[i].sort); });
            cell(headers,button,i);
        }
        table.Children().Append(headers);
        list_.MaxHeight(344);
        table.Children().Append(list_);
        controls::ScrollViewer table_scroll;
        table_scroll.HorizontalScrollMode(controls::ScrollMode::Enabled);
        table_scroll.HorizontalScrollBarVisibility(controls::ScrollBarVisibility::Auto);
        table_scroll.VerticalScrollMode(controls::ScrollMode::Disabled);
        table_scroll.VerticalScrollBarVisibility(controls::ScrollBarVisibility::Disabled);
        table_scroll.Content(table);
        content.Children().Append(card(table_scroll,{6,0,6,6}));
        auto power_note = label(L"Bus max is advertised. The Windows hub API does not provide USB-C PD contracts or live electrical readings.",12);
        power_note.TextWrapping(xaml::TextWrapping::Wrap);
        content.Children().Append(power_note);

        content.Children().Append(heading(L"Traffic"));
        content.Children().Append(graph_panel_);
        controls::ScrollViewer scroll;
        scroll.Content(content);

        controls::Grid root;
        controls::RowDefinition chrome_row;
        chrome_row.Height({1,xaml::GridUnitType::Auto});
        root.RowDefinitions().Append(chrome_row);
        controls::RowDefinition page_row;
        page_row.Height({1,xaml::GridUnitType::Star});
        root.RowDefinitions().Append(page_row);
        root.Children().Append(title);
        controls::Grid::SetRow(scroll,1);
        root.Children().Append(scroll);
        window_.Content(root);
        window_.ExtendsContentIntoTitleBar(true);
        window_.SetTitleBar(title);
        const auto native = window_.as<IWindowNative>();
        winrt::check_hresult(native->get_WindowHandle(&hwnd_));
        SetWindowSubclass(hwnd_,window_message,1,reinterpret_cast<DWORD_PTR>(this));
        window_.Closed([this](auto&&,auto&&) {
            timer_.Stop();
            if (hwnd_) RemoveWindowSubclass(hwnd_,window_message,1);
        });
        timer_.Interval(std::chrono::seconds(1));
        timer_.Tick([this](auto&&,auto&&) {
            if (refresh_pending_) { refresh_pending_ = false; rebuild(); }
            usb_.sample();
            if (sort_.column == SortColumn::use || sort_.column == SortColumn::receive || sort_.column == SortColumn::send)
                show_order(row_order(usb_.model().rows(),sort_),selected_instance());
            update_rates();
        });
        rebuild();
        window_.Activate();
        timer_.Start();
    }

private:
    static LRESULT CALLBACK window_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                           UINT_PTR, DWORD_PTR data) {
        if (message == WM_DEVICECHANGE) reinterpret_cast<MonitorWindow*>(data)->refresh_pending_ = true;
        return DefSubclassProc(window,message,wparam,lparam);
    }

    void elevate() {
        std::wstring path(32768,L'\0');
        const auto size = GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
        if (size && size < path.size() &&
            reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd_,L"runas",path.c_str(),L"/GUI",nullptr,SW_SHOWNORMAL)) > 32)
            window_.Close();
    }

    std::wstring selected_instance() const {
        const auto& rows = usb_.model().rows();
        const auto selected = list_.SelectedIndex();
        return selected >= 0 && static_cast<size_t>(selected) < order_.size() ?
            rows[order_[static_cast<size_t>(selected)]].device.instance : std::wstring{};
    }

    void show_order(std::vector<size_t> order, std::wstring_view previous, bool force = false) {
        if (!force && order == order_) return;
        rebuilding_ = true;
        list_.Items().Clear();
        int selected = -1, first_fault = -1;
        for (size_t position = 0; position < order.size(); ++position) {
            const auto index = order[position];
            const auto& device = usb_.model().rows()[index].device;
            list_.Items().Append(items_[index]);
            if (device.instance == previous) selected = static_cast<int>(position);
            if (device.unidentified && first_fault < 0) first_fault = static_cast<int>(position);
        }
        order_ = std::move(order);
        list_.SelectedIndex(selected < 0 ? first_fault : selected);
        rebuilding_ = false;
    }

    void sort_by(SortColumn column) {
        select_sort(sort_,column);
        for (size_t i = 0; i < table_columns.size(); ++i) {
            std::wstring caption = table_columns[i].caption;
            if (table_columns[i].sort == sort_.column) caption += sort_.descending ? L" ↓" : L" ↑";
            headers_[i].Content(winrt::box_value(winrt::hstring(caption)));
        }
        show_order(row_order(usb_.model().rows(),sort_),selected_instance());
    }

    void rebuild() {
        const auto previous = selected_instance();
        rebuilding_ = true;
        usb_.refresh();
        const auto& rows = usb_.model().rows();
        items_.clear();
        values_.clear();
        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            auto grid = table_grid();
            controls::CheckBox checkbox;
            checkbox.MinWidth(0);
            xaml::Automation::AutomationProperties::SetName(checkbox, winrt::hstring(L"Graph " + row.device.name));
            checkbox.IsChecked(winrt::box_value(row.graph).as<winrt::Windows::Foundation::IReference<bool>>());
            checkbox.Checked([this,i](auto&&,auto&&) { graph_selected(i,true); });
            checkbox.Unchecked([this,i](auto&&,auto&&) { graph_selected(i,false); });
            cell(grid,checkbox,0);
            const auto& device = row.device;
            const std::array<std::wstring,9> fields{
                device.name,device.speed,
                device.power ? std::to_wstring(device.power->max_bus_milliamps) : L"—",
                device.power ? (device.power->supports_self_power ? L"Self power capable" : L"Bus powered") : L"—",
                device.connector == ConnectorType::usb_c ? L"Unavailable" : L"—",
                device.path,connector_label(device.connector),device.capability,device.port
            };
            int column = 1;
            for (const auto& field : fields) cell(grid,label(field),column++);
            TableRate values{label(L"—"),label(L"—"),label(L"—")};
            cell(grid,values.usage,column++);
            cell(grid,values.receive,column++);
            cell(grid,values.send,column);
            values_.push_back(values);
            controls::ListViewItem item;
            item.HorizontalContentAlignment(xaml::HorizontalAlignment::Stretch);
            item.Padding({0,0,0,0});
            item.MinHeight(30);
            item.Content(grid);
            items_.push_back(item);
        }
        show_order(row_order(rows,sort_),previous,true);
        elevate_.Visibility(usb_.status()==ERROR_ACCESS_DENIED ? xaml::Visibility::Visible : xaml::Visibility::Collapsed);
        rebuild_graphs();
        update_rates();
    }

    void graph_selected(size_t index, bool checked) {
        if (rebuilding_ || index >= usb_.model().rows().size()) return;
        usb_.model().set_graph(index, checked);
        if (sort_.column == SortColumn::graph)
            show_order(row_order(usb_.model().rows(),sort_),selected_instance());
        rebuild_graphs();
        update_rates();
    }

    void rebuild_graphs() {
        graphs_.clear();
        graph_panel_.Children().Clear();
        graph_panel_.Spacing(8);
        const auto& rows = usb_.model().rows();
        for (size_t i=0; i<rows.size(); ++i) {
            if (!rows[i].graph) continue;
            controls::StackPanel chart;
            chart.Spacing(6);
            chart.Children().Append(heading(rows[i].device.name, 16));
            DisplayedGraph graph{i,label(L""),controls::Canvas{}};
            graph.plot.Height(70);
            chart.Children().Append(graph.subtitle);
            chart.Children().Append(graph.plot);
            graph_panel_.Children().Append(card(chart,{16,14,16,14}));
            graphs_.push_back(graph);
        }
        if (graphs_.empty())
            graph_panel_.Children().Append(card(label(L"Tick devices in the table to show their graphs."),{16,14,16,14}));
    }

    void update_graph(const Row& row, const DisplayedGraph& graph) {
        const auto scale = graph_scale(row);
        const auto width = graph.plot.ActualWidth();
        const auto sample = row.history.empty() ? std::nullopt : row.history.back();
        auto subtitle = sample ? L"Receive " + format_rate(sample->rx) + L"  ·  Send " + format_rate(sample->tx) +
            L"  ·  Scale " + format_rate(scale) : std::wstring(L"Waiting for a measured sample");
        graph.subtitle.Text(winrt::hstring(subtitle));
        graph.plot.Children().Clear();
        if (width <= 0) return;
        for (bool receive : {true,false}) {
            xaml::Shapes::Polyline line{nullptr};
            const auto colour = receive ? winrt::Windows::UI::Color{255,46,142,218} : winrt::Windows::UI::Color{255,42,169,118};
            const auto brush = xaml::Media::SolidColorBrush(colour);
            int position = static_cast<int>(MonitorModel::history_length-row.history.size());
            for (const auto& point : row.history) {
                const auto x = static_cast<float>(width*position++/(MonitorModel::history_length-1));
                if (!point) { line = nullptr; continue; }
                if (!line) {
                    line = xaml::Shapes::Polyline{};
                    line.Stroke(brush);
                    line.StrokeThickness(2);
                    graph.plot.Children().Append(line);
                }
                const auto rate = receive ? point->rx : point->tx;
                line.Points().Append({x,static_cast<float>(68-65*rate/scale)});
            }
        }
    }

    void update_rates() {
        const auto& rows = usb_.model().rows();
        const auto mapped = std::ranges::count_if(rows,[](const Row& row) { return row.previous.has_value(); });
        const auto code = usb_.status();
        auto state = std::to_wstring(rows.size()) + L" USB devices  ·  Live counters for " +
                     std::to_wstring(mapped) + L"  ·  Link use uses negotiated speed";
        if (code == ERROR_ACCESS_DENIED) state = L"Enable traffic to let Windows report per-device bytes.";
        else if (code) state = L"Traffic tracing unavailable (Windows error " + std::to_wstring(code) + L").";
        else if (usb_.model().lost_events()) state += L"  ·  Windows dropped trace events";
        status_.Text(winrt::hstring(state));
        for (size_t i=0; i<rows.size(); ++i) {
            const auto& row = rows[i];
            const auto sample = row.history.empty() ? std::nullopt : row.history.back();
            values_[i].usage.Text(winrt::hstring(format_link_use(row.device.link,sample)));
            values_[i].receive.Text(sample ? winrt::hstring(format_rate(sample->rx)) : L"—");
            values_[i].send.Text(sample ? winrt::hstring(format_rate(sample->tx)) : L"—");
        }
        for (const auto& graph : graphs_) update_graph(rows[graph.row],graph);
    }

    WindowsMonitor usb_;
    xaml::Window window_;
    xaml::DispatcherTimer timer_;
    controls::ListView list_;
    std::array<controls::Button,table_columns.size()> headers_;
    std::vector<controls::ListViewItem> items_;
    std::vector<size_t> order_;
    TableSort sort_;
    controls::Button elevate_;
    Text status_;
    controls::StackPanel graph_panel_;
    std::vector<TableRate> values_;
    std::vector<DisplayedGraph> graphs_;
    HWND hwnd_ = nullptr;
    bool rebuilding_ = false, refresh_pending_ = false;
};

struct App : xaml::ApplicationT<App,xaml::Markup::IXamlMetadataProvider> {
    xaml::Markup::IXamlType GetXamlType(const winrt::Windows::UI::Xaml::Interop::TypeName& type) { return types.GetXamlType(type); }
    xaml::Markup::IXamlType GetXamlType(const winrt::hstring& name) { return types.GetXamlType(name); }
    winrt::com_array<xaml::Markup::XmlnsDefinition> GetXmlnsDefinitions() { return types.GetXmlnsDefinitions(); }
    void OnLaunched(const xaml::LaunchActivatedEventArgs&) {
        Resources().MergedDictionaries().Append(controls::XamlControlsResources{});
        monitor = std::make_unique<MonitorWindow>();
    }
    xaml::XamlTypeInfo::XamlControlsXamlMetaDataProvider types;
    std::unique_ptr<MonitorWindow> monitor;
};
}

int kw::usb::run_gui() {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    xaml::Application::Start([](const auto&) { winrt::make<App>(); });
    return 0;
}
