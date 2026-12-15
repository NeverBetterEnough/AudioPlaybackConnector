#pragma once
#include <dwmapi.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#pragma comment(lib, "dwmapi.lib")

HWND g_volumeWindow = nullptr;
HWND g_volumeChild = nullptr;
DesktopWindowXamlSource g_volumeSource = nullptr;
winrt::com_ptr<IDesktopWindowXamlSourceNative2> g_volumeSourceNative;
Border g_volumeBorder = nullptr;
Slider g_volumeSlider = nullptr;
TextBlock g_volumeValue = nullptr;
Button g_volumeMute = nullptr;
SymbolIcon g_volumeIcon = nullptr;
StackPanel g_volumePanel = nullptr;
PhoneVolumeState g_phoneVolumeDisplay;
bool g_updatingVolume = false;
constexpr int PHONE_VOLUME_WIDTH = 88;
int g_volumeWheelRemainder = 0;
int g_lastAudiblePhoneVolume = 50;
uint64_t g_volumeClosedAt = 0;
RECT g_volumeAnchor{};
bool g_volumeWasActive = false;

void PlacePhoneVolumeWindow();

void HidePhoneVolumeFlyout()
{
	if (g_volumeWindow && IsWindowVisible(g_volumeWindow))
	{
		ShowWindow(g_volumeWindow, SW_HIDE);
		g_volumeClosedAt = GetTickCount64();
	}
}

LRESULT CALLBACK PhoneVolumeWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_ACTIVATE:
		if (LOWORD(wParam) != WA_INACTIVE) g_volumeWasActive = true;
		else if (g_volumeWasActive)
		{
			DWORD process = 0;
			const auto next = reinterpret_cast<HWND>(lParam);
			GetWindowThreadProcessId(next, &process);
			// XAML islands transfer activation to an internal focus window in the
			// same process. That is not a click outside this volume panel.
			DiagnosticLog(L"volume activation transfer internal=" + std::to_wstring(process == GetCurrentProcessId()));
			if (process != GetCurrentProcessId() || next == g_settingsWnd) HidePhoneVolumeFlyout();
		}
		return 0;
	case WM_CLOSE:
		HidePhoneVolumeFlyout();
		return 0;
	case WM_KEYDOWN:
		if (wParam == VK_ESCAPE) { HidePhoneVolumeFlyout(); return 0; }
		break;
	case WM_ERASEBKGND:
		return 1;
	case WM_SIZE:
		if (g_volumeChild) SetWindowPos(g_volumeChild, nullptr, 0, 0, LOWORD(lParam), HIWORD(lParam), SWP_NOZORDER | SWP_SHOWWINDOW);
		return 0;
	case WM_DPICHANGED:
		if (g_volumeBorder) PlacePhoneVolumeWindow();
		return 0;
	}
	return DefWindowProcW(window, message, wParam, lParam);
}

void PlacePhoneVolumeWindow()
{
	if (!g_volumeWindow || !g_volumeBorder) return;
	const auto dpi = GetDpiForWindow(g_volumeWindow);
	g_volumeBorder.Measure({ PHONE_VOLUME_WIDTH, 1000 });
	const int width = MulDiv(PHONE_VOLUME_WIDTH, dpi, 96);
	const auto desired = static_cast<int>(std::ceil(g_volumeBorder.DesiredSize().Height));
	const int height = MulDiv(desired > 0 ? desired : 264, dpi, 96);
	MONITORINFO monitor{ sizeof(monitor) };
	GetMonitorInfoW(MonitorFromRect(&g_volumeAnchor, MONITOR_DEFAULTTONEAREST), &monitor);
	const auto& work = monitor.rcWork;
	const int gap = MulDiv(8, dpi, 96);
	const int left = (std::clamp)(g_volumeAnchor.right - width, work.left, (std::max)(work.left, work.right - width));
	LONG top = g_volumeAnchor.top - height - gap;
	if (top < work.top) top = g_volumeAnchor.bottom + gap;
	top = (std::clamp)(top, work.top, (std::max)(work.top, work.bottom - height));
	SetWindowPos(g_volumeWindow, HWND_TOPMOST, left, top, width, height, SWP_NOACTIVATE);
}

void ClosePhoneVolumeWindow()
{
	if (g_volumeWindow) DestroyWindow(g_volumeWindow);
	g_volumeWindow = nullptr;
	g_volumeChild = nullptr;
	if (g_volumeSource) g_volumeSource.Close();
	g_volumeSourceNative = nullptr;
	g_volumeSource = nullptr;
}

void HideTrayHostIfIdle()
{
	if ((!g_xamlMenu || !g_xamlMenu.IsOpen()) &&
		(!g_xamlFlyout || !g_xamlFlyout.IsOpen())) ShowWindow(g_hWnd, SW_HIDE);
}

void RefreshPhoneVolumeView()
{
	if (!g_volumeSlider) return;
	const bool connected = g_connectionEnabled && g_receiverLifecycle.TransportReady();
	const bool available = connected && g_phoneVolumeDisplay.available;
	g_updatingVolume = true;
	g_volumeSlider.IsEnabled(available);
	g_volumeMute.IsEnabled(available);
	std::wstring status;
	bool silent = false;
	if (available)
	{
		const auto percent = PhoneVolumePercent(g_phoneVolumeDisplay.volume);
		g_volumeSlider.Value(percent);
		g_volumeValue.Text(std::to_wstring(percent) + L"%");
		if (percent > 0) g_lastAudiblePhoneVolume = percent;
		silent = g_phoneVolumeDisplay.muted || percent == 0;
		if (g_phoneVolumeDisplay.muted) status = _(L"Muted");
	}
	else
	{
		g_volumeSlider.Value(0);
		g_volumeValue.Text(L"\u2014");
		status = !g_connectionEnabled ? _(L"Temporarily disabled") :
			(connected ? _(L"Play audio on the phone to adjust its volume") : _(L"Phone not connected"));
		if (connected && FAILED(g_phoneVolumeDisplay.error) && g_phoneVolumeDisplay.error != HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
			status = _(L"Could not change phone volume");
	}
	g_volumeIcon.Symbol(silent ? Symbol::Mute : Symbol::Volume);
	const auto action = silent ? _(L"Unmute phone audio") : _(L"Mute phone audio");
	winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(g_volumeMute, action);
	ToolTipService::SetToolTip(g_volumeMute, winrt::box_value(action));
	// Keep connection details available on hover and to screen readers without
	// adding labels or changing the compact panel's height.
	std::wstring detail = g_targetDeviceName.empty() ? _(L"No phone selected") : g_targetDeviceName;
	if (!status.empty()) detail += L"\n" + status;
	ToolTipService::SetToolTip(g_volumeBorder, winrt::box_value(detail));
	winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetHelpText(g_volumeSlider, detail);
	g_updatingVolume = false;
	if (g_volumeWindow && IsWindowVisible(g_volumeWindow)) PlacePhoneVolumeWindow();
}

void UpdatePhoneVolumeDisplay(const PhoneVolumeState& state)
{
	if (PhoneVolumeChangePending()) return;
	g_phoneVolumeDisplay = state;
	RefreshPhoneVolumeView();
}

void InvalidatePhoneVolumeDisplay()
{
	g_phoneVolumeDisplay = {};
	RefreshPhoneVolumeView();
}

void ChangePhoneVolumeSlider(double value)
{
	if (g_updatingVolume || !g_volumeSlider.IsEnabled()) return;
	const auto percent = (std::clamp)(static_cast<int>(std::lround(value)), 0, 100);
	g_phoneVolumeDisplay.volume = percent / 100.0f;
	if (percent > 0)
	{
		g_lastAudiblePhoneVolume = percent;
		g_phoneVolumeDisplay.muted = false;
	}
	RefreshPhoneVolumeView();
	RequestPhoneVolumeChange({ true, percent / 100.0f, percent > 0, false });
}

void SetupVolumeFlyout()
{
	g_volumeValue = TextBlock();
	g_volumeValue.FontSize(18);
	g_volumeValue.TextAlignment(TextAlignment::Center);
	g_volumeValue.Margin({ 0, 0, 0, 6 });
	g_volumeSlider = Slider();
	g_volumeSlider.Minimum(0);
	g_volumeSlider.Maximum(100);
	g_volumeSlider.StepFrequency(1);
	g_volumeSlider.SmallChange(2);
	g_volumeSlider.LargeChange(10);
	g_volumeSlider.Orientation(Orientation::Vertical);
	g_volumeSlider.Height(172);
	g_volumeSlider.HorizontalAlignment(HorizontalAlignment::Center);
	winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(g_volumeSlider, _(L"Phone volume"));
	g_volumeSlider.ValueChanged([](const auto&, const auto& args) { ChangePhoneVolumeSlider(args.NewValue()); });
	g_volumeIcon = SymbolIcon(Symbol::Volume);
	g_volumeMute = Button();
	g_volumeMute.Content(g_volumeIcon);
	g_volumeMute.HorizontalAlignment(HorizontalAlignment::Center);
	g_volumeMute.Width(36);
	g_volumeMute.Height(32);
	g_volumeMute.Margin({ 0, 4, 0, 0 });
	g_volumeMute.Click([](const auto&, const auto&) {
		if (!g_volumeMute.IsEnabled()) return;
		const bool silent = g_phoneVolumeDisplay.muted || PhoneVolumePercent(g_phoneVolumeDisplay.volume) == 0;
		PhoneVolumeChange change{ false, 0, true, !silent };
		if (silent && PhoneVolumePercent(g_phoneVolumeDisplay.volume) == 0)
		{
			change.setVolume = true;
			change.volume = g_lastAudiblePhoneVolume / 100.0f;
			g_phoneVolumeDisplay.volume = change.volume;
		}
		g_phoneVolumeDisplay.muted = !silent;
		RefreshPhoneVolumeView();
		RequestPhoneVolumeChange(change);
	});
	g_volumePanel = StackPanel();
	g_volumePanel.Width(PHONE_VOLUME_WIDTH - 26);
	for (const auto& child : std::vector<UIElement>{ g_volumeValue, g_volumeSlider, g_volumeMute })
		g_volumePanel.Children().Append(child);
	g_volumePanel.PointerWheelChanged([](const auto&, const auto& args) {
		if (!g_volumeSlider.IsEnabled()) return;
		g_volumeWheelRemainder += args.GetCurrentPoint(g_volumePanel).Properties().MouseWheelDelta();
		const int steps = g_volumeWheelRemainder / WHEEL_DELTA;
		g_volumeWheelRemainder %= WHEEL_DELTA;
		g_volumeSlider.Value((std::clamp)(g_volumeSlider.Value() + steps * 2, 0.0, 100.0));
		args.Handled(true);
	});
	g_volumePanel.KeyDown([](const auto&, const auto& args) {
		if (args.Key() == winrt::Windows::System::VirtualKey::Escape) { HidePhoneVolumeFlyout(); args.Handled(true); }
	});
	WNDCLASSEXW windowClass{ .cbSize = sizeof(windowClass), .lpfnWndProc = PhoneVolumeWindowProc,
		.hInstance = g_hInst, .hCursor = LoadCursorW(nullptr, IDC_ARROW), .lpszClassName = L"AudioPlaybackConnector.Volume" };
	RegisterClassExW(&windowClass);
	g_volumeWindow = CreateWindowExW(WS_EX_TOPMOST, windowClass.lpszClassName, _(L"Phone volume"),
		WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, g_hInst, nullptr);
	THROW_LAST_ERROR_IF(!g_volumeWindow);
	g_volumeSource = DesktopWindowXamlSource();
	g_volumeSourceNative = g_volumeSource.as<IDesktopWindowXamlSourceNative2>();
	winrt::check_hresult(g_volumeSourceNative->AttachToWindow(g_volumeWindow));
	winrt::check_hresult(g_volumeSourceNative->get_WindowHandle(&g_volumeChild));
	g_volumeBorder = Border();
	g_volumeBorder.Width(PHONE_VOLUME_WIDTH);
	g_volumeBorder.Padding({ 12, 12, 12, 12 });
	g_volumeBorder.BorderThickness({ 1, 1, 1, 1 });
	g_volumeBorder.CornerRadius({ 8, 8, 8, 8 });
	g_volumeBorder.Child(g_volumePanel);
	g_volumeSource.Content(g_volumeBorder);
	const MARGINS margins{ 1, 1, 1, 1 };
	DwmExtendFrameIntoClientArea(g_volumeWindow, &margins);
	const int corners = 2;
	DwmSetWindowAttribute(g_volumeWindow, static_cast<DWMWINDOWATTRIBUTE>(33), &corners, sizeof(corners));
	RefreshPhoneVolumeView();
}

void ShowPhoneVolumeFlyout(bool keyboard)
{
	if (IsWindowVisible(g_volumeWindow)) { HidePhoneVolumeFlyout(); return; }
	if (!keyboard && GetTickCount64() - g_volumeClosedAt < 250) return;
	if (g_xamlMenu) g_xamlMenu.Hide();
	if (g_xamlFlyout) g_xamlFlyout.Hide();
	g_volumeWasActive = false;
	g_volumeWheelRemainder = 0;
	if (FAILED(Shell_NotifyIconGetRect(&g_niid, &g_volumeAnchor)))
	{
		POINT point{};
		GetCursorPos(&point);
		g_volumeAnchor = { point.x, point.y, point.x + 1, point.y + 1 };
	}
	SetWindowPos(g_volumeWindow, nullptr, g_volumeAnchor.left, g_volumeAnchor.top, 1, 1, SWP_NOZORDER | SWP_NOACTIVATE);
	DWORD light = 1;
	DWORD bytes = sizeof(light);
	RegGetValueW(HKEY_CURRENT_USER, LR"(Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
	const auto theme = light ? ElementTheme::Light : ElementTheme::Dark;
	g_volumePanel.RequestedTheme(theme);
	g_volumeBorder.Background(winrt::Windows::UI::Xaml::Media::SolidColorBrush(light ? winrt::Windows::UI::Color{ 255, 249, 249, 249 } : winrt::Windows::UI::Color{ 255, 32, 32, 32 }));
	g_volumeBorder.BorderBrush(winrt::Windows::UI::Xaml::Media::SolidColorBrush(light ? winrt::Windows::UI::Color{ 255, 210, 210, 210 } : winrt::Windows::UI::Color{ 255, 70, 70, 70 }));
	const BOOL dark = !light;
	DwmSetWindowAttribute(g_volumeWindow, static_cast<DWMWINDOWATTRIBUTE>(20), &dark, sizeof(dark));
	RefreshPhoneVolumeView();
	PlacePhoneVolumeWindow();
	SetWindowPos(g_volumeWindow, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
	// A tray popup is a real accessible window, without its own taskbar button.
	winrt::com_ptr<ITaskbarList> taskbar;
	if (SUCCEEDED(CoCreateInstance(__uuidof(TaskbarList), nullptr, CLSCTX_INPROC_SERVER, __uuidof(ITaskbarList), taskbar.put_void())) &&
		SUCCEEDED(taskbar->HrInit())) taskbar->DeleteTab(g_volumeWindow);
	SetForegroundWindow(g_volumeWindow);
	if (g_volumeSlider.IsEnabled()) g_volumeSlider.Focus(keyboard ? FocusState::Keyboard : FocusState::Pointer);
	else SetFocus(g_volumeWindow);
	RECT actual{};
	GetWindowRect(g_volumeWindow, &actual);
	DiagnosticLog(L"volume window opened width=" + std::to_wstring(actual.right - actual.left) + L" height=" +
		std::to_wstring(actual.bottom - actual.top) + L" visible=" + std::to_wstring(IsWindowVisible(g_volumeWindow)));
	PollAudioHealth();
}
