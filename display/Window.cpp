
#include <climits>
#include <fstream>
#include "Display.h"
#include "Palette.h"
#include "Window.h"
#include "../Resource.h"
#include "../Context.h"
#include "../maxy/json.h"
#include "../maxy/strings.h"

namespace Wenv::Display {


int CALLBACK EnumFontFamExProc (
    const LOGFONT *lpelfe,
    const TEXTMETRIC *lpntme,
    DWORD FontType,
    LPARAM lParam)
{
    auto *fontList = reinterpret_cast<std::vector<std::wstring>*>(lParam);

    if (!(lpntme->tmPitchAndFamily & TMPF_FIXED_PITCH))
    {
        if (fontList->empty () || fontList->back () != lpelfe->lfFaceName)
        {
            fontList->push_back (lpelfe->lfFaceName);
        }
    }

    return 1;
}

std::vector<std::wstring> GetMonospaceFonts (HDC hdc)
{
    std::vector<std::wstring> monospaceFonts;

    LOGFONT lf = { 0 };
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfFaceName[0] = L'\0';
    lf.lfPitchAndFamily = FIXED_PITCH;

    EnumFontFamiliesEx (hdc, &lf, (FONTENUMPROC) EnumFontFamExProc, (LPARAM) &monospaceFonts, 0);

    return monospaceFonts;
}

// Save a serialized context into the cache file, overwriting its contents
void save_cache (const maxy::data::json &data)
{
	std::ofstream f { "cache.json" };

	if (f)
	{
		f << data;
	}
}

// Load the cache file contents (an empty object when the file is absent)
maxy::data::json load_cache ()
{
	std::ifstream f { "cache.json" };

	if (!f)
	{
		// No cache file yet
		return maxy::data::json::make_object ();
	}

	return maxy::data::json::parse (f);
}


Window::Window(HINSTANCE hInstance, std::wstring title, std::wstring className):
	hwnd {NULL}, 
	hdc {NULL}, 
	font_name {L"Consolas"},
	char_width {0},
	char_height {32},
	current_palette {new Palette()},
	hFont {NULL},
	persistent_context {new ::Wenv::Context { "persistent" }}
{
	// Restore the per-file positions saved by the previous run, if any
	auto cache = load_cache ();
	persistent_context->deserialize (cache);

    WNDCLASSEXW wcex;
    wcex.cbSize = sizeof(WNDCLASSEX);
    wcex.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wcex.lpfnWndProc = Window::WndProc;
    wcex.cbClsExtra = 0;
    wcex.cbWndExtra = 0;
    wcex.hInstance = hInstance;
    wcex.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_WENV));
    wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wcex.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wcex.lpszMenuName = MAKEINTRESOURCEW(IDC_WENV);
    wcex.lpszClassName = className.c_str();
    wcex.hIconSm = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_SMALL));

    RegisterClassExW(&wcex);

    hwnd = CreateWindowW(className.c_str(), title.c_str(), WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, nullptr, nullptr, hInstance, this);

    if (hwnd) {

        initialize ();

        hdc = GetDC(hwnd);

	    set_font (font_name);

        monospace_fonts = GetMonospaceFonts(hdc);
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);

        RECT client_rect;
        GetClientRect (hwnd, &client_rect);
        SendMessage (hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM (client_rect.right - client_rect.left, client_rect.bottom - client_rect.top));

        // Start the cursor blinker thread (it waits on the condition variable,
        // so it consumes no CPU while sleeping)
        blinker_thread = std::thread (&Window::blinker_loop, this);
    }
}

// The blinker thread body: twice a second toggle the current display's cursor
// blink phase and invalidate the character cell under the cursor, so the
// WM_PAINT handler redraws it in the new phase
void Window::blinker_loop ()
{
    while (!blinker_stop)
    {
        std::unique_lock<std::mutex> lock (blinker_mutex);
        blinker_wakeup.wait_for (lock, std::chrono::milliseconds (500));

        if (blinker_stop)
        {
            break;
        }

        Display *d = current_display;

        if (d == nullptr)
        {
            continue;
        }

        d->cursor_blink = !d->cursor_blink;

        // The cell of an invisible cursor is already correct on the screen
        if (d->is_cursor_visible && char_width > 0 && char_height > 0)
        {
            const Pos &cp = d->cursor_position;

            // A small margin around the cell clears any anti-aliasing pixels
            // the previous cursor phase may have left at its edges
            RECT cursor_rect
            {
                cp.x * char_width - 1,
                cp.y * char_height,
                (cp.x + 1) * char_width + 1,
                (cp.y + 1) * char_height
            };

            InvalidateRect (hwnd, &cursor_rect, FALSE);
        }
    }
}

void Window::add_display (const std::string &n, Display *d)
{
    displays[n] = d;
    d->window = this;
}

void Window::activate_current ()
{
    auto name = maxy::strings::utf8towchar("wenv — ") + current_display->name;

    SetWindowText (hwnd, name.c_str ());

    if (container_width > 0 && container_height > 0)
    {
        current_display->with_palette (current_palette)
            ->resize (static_cast<size_t>(container_width), static_cast<size_t>(container_height));
    }
}

void Window::set_display (const std::string &n)
{
    Display *d = get_display (n);

    if (d == current_display)
    {
        return;
    }

    current_display = d;

    display_stack.push_back (d);

    activate_current ();
}

bool Window::pop_display ()
{
    if (!display_stack.empty ())
    {
        display_stack.pop_back ();
    }

    if (display_stack.empty ())
    {
        return false;
    }

    current_display = display_stack.back ();

    activate_current ();

    return true;
}

void Window::close_current_display ()
{
    if (!pop_display ())
    {
        DestroyWindow (hwnd);
    }
    else
    {
        invalidate_modified ();
    }
}

Display *Window::get_display (const std::string &n)
{
    if (displays.find (n) == displays.end ()) {
        return displays.begin ()->second;
    }
    else
    {
        return displays[n];
    }
}

Window::~Window()
{
    // Stop the blinker thread before the window is torn down; the condition
    // variable wakeup makes it return immediately
    blinker_stop = true;
    blinker_wakeup.notify_all ();

    if (blinker_thread.joinable ())
    {
        blinker_thread.join ();
    }

    if (hFont)
    {
        DeleteObject (hFont);
    }

if (hdc)
	{
		ReleaseDC (hwnd, hdc);
	}

	// Save the per-file positions to be restored on the next run
	save_cache (persistent_context->serialize ());

	delete persistent_context;
	current_display = nullptr;
}

LRESULT CALLBACK Window::WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    Window* pWindow = nullptr;

    if (message == WM_NCCREATE)
    {
        CREATESTRUCT* pCreateStruct = reinterpret_cast<CREATESTRUCT*>(lParam);
        pWindow = reinterpret_cast<Window*>(pCreateStruct->lpCreateParams);
        SetWindowLongPtr(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(pWindow));
    }
    else
    {
        pWindow = reinterpret_cast<Window*>(GetWindowLongPtr(hWnd, GWLP_USERDATA));
    }

    if (!pWindow)
    {
        return DefWindowProc (hWnd, message, wParam, lParam);
    }

    switch (message)
    {
    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            BeginPaint(hWnd, &ps);
            // Redraw only the characters covered by the update rectangle
            pWindow->draw(ps.hdc, ps.rcPaint);
            EndPaint(hWnd, &ps);
        }
        break;

    case WM_SIZING:
        pWindow->handle_resizing (wParam, lParam);
        break;

    case WM_SIZE:
        {
            if (wParam != SIZE_MINIMIZED)
            {
                pWindow->handle_resize (wParam, lParam);
            }
        }
        break;

    case WM_ERASEBKGND:
        return 1;

    case WM_CLOSE:
        DestroyWindow (hWnd);
        break;

    case WM_DESTROY:
        PostQuitMessage(0);
        break;

    case WM_KEYDOWN:
        pWindow->handle_keydown (wParam, lParam);
        break;

    case WM_KEYUP:
        pWindow->handle_keyup (wParam, lParam);
        break;

    case WM_SYSKEYDOWN:

        if (wParam == VK_SHIFT)
        {
            // Alt+Shift switches keyboard layout
            ActivateKeyboardLayout ((HKL) HKL_NEXT, 0);
        }

        pWindow->handle_keydown (wParam, 0);
        break;

    case WM_SYSKEYUP:
        pWindow->handle_keyup (wParam, 0);
        break;

    case WM_KILLFOCUS:
        // The keys held when the focus is lost never get their releases:
        // release them all so the apps do not see the modifiers stuck
        pWindow->handle_killfocus ();
        break;

    case WM_LBUTTONDOWN:
        pWindow->handle_mouse_click (wParam, lParam, false, false);
        break;
    case WM_LBUTTONDBLCLK:
        pWindow->handle_mouse_click (wParam, lParam, false, true);
        break;
    case WM_RBUTTONDOWN:
        pWindow->handle_mouse_click (wParam, lParam, true, false);
        break;
    case WM_MBUTTONDOWN:
        pWindow->handle_keydown (VK_MBUTTON, 0);
        break;
    case WM_LBUTTONUP:
        pWindow->handle_keyup (VK_LBUTTON, 0);
        break;
    case WM_RBUTTONUP:
        pWindow->handle_keyup (VK_RBUTTON, 0);
        break;
    case WM_MBUTTONUP:
        pWindow->handle_keyup (VK_MBUTTON, 0);
        break;
    case WM_MOUSEMOVE:
        pWindow->handle_mousemove (wParam, lParam);
        break;
    case WM_MOUSEWHEEL:
        pWindow->handle_mouse_wheel (wParam, lParam);
        break;

    default:
        return DefWindowProc(hWnd, message, wParam, lParam);
    }

    return 0;    
}

void Window::set_font(std::wstring name) {
    if (hFont) {
        DeleteObject(hFont);
    }
    
    font_name = name;

    hFont = CreateFontW(
        char_height,
        0,
        0,
        0,
        FW_NORMAL,
        FALSE,
        FALSE,
        0,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        DEFAULT_QUALITY,
        DEFAULT_PITCH | FF_MODERN,
        font_name.c_str()
    );

    if (hFont == NULL) return;

    SelectObject(hdc, hFont);
    
    TEXTMETRIC tm;
    GetTextMetrics(hdc, &tm);
    
    char_width = tm.tmAveCharWidth;
    char_height = tm.tmHeight;
}

void Window::handle_resizing (WPARAM wParam, LPARAM lParam)
{
    if (char_width <= 0 || char_height <= 0)
    {
        return;
    }

    RECT client_rect, window_rect;
    GetClientRect (hwnd, &client_rect);
    GetWindowRect (hwnd, &window_rect);

    // Compute size difference between window client area and its gross area
    int dw = (window_rect.right - window_rect.left) - (client_rect.right - client_rect.left);
    int dh = (window_rect.bottom - window_rect.top) - (client_rect.bottom - client_rect.top);

    // Supposed new window size
    RECT *rect = (RECT *) lParam;

    // Sizes in pixels
    int width_px = rect->right - rect->left;
    int height_px = rect->bottom - rect->top;

    // Sizes in characters
    int width_chars = (width_px - dw) / char_width;
    int height_chars = (height_px - dh) / char_height;

    // Target width in pixels (snapped to character size)
    int target_width = width_chars * char_width + dw;
    int target_height = height_chars * char_height + dh;

    // Now adjust the dragged edge position
    if (wParam == WMSZ_RIGHT || wParam == WMSZ_BOTTOMRIGHT || wParam == WMSZ_TOPRIGHT)
    {
        // Adjust right edge
        rect->right = rect->left + target_width;
    }

    if (wParam == WMSZ_LEFT || wParam == WMSZ_BOTTOMLEFT || wParam == WMSZ_TOPLEFT)
    {
        // Adjust left edge
        rect->left = rect->right - target_width;
    }

    if (wParam == WMSZ_BOTTOM || wParam == WMSZ_BOTTOMLEFT || wParam == WMSZ_BOTTOMRIGHT)
    {
        // Adjust bottom edge
        rect->bottom = rect->top + target_height;
    }

    if (wParam == WMSZ_TOP || wParam == WMSZ_TOPLEFT || wParam == WMSZ_TOPRIGHT)
    {
        // Adjust top edge
        rect->top = rect->bottom - target_height;
    }
}

void Window::handle_resize (WPARAM wParam, LPARAM lParam)
{
    if (char_width <= 0 || char_height <= 0)
    {
        return;
    }

    int width_px = LOWORD (lParam);
    int height_px = HIWORD (lParam);

	container_width = width_px / char_width;
	container_height = height_px / char_height;

	if (container_width > 0 && container_height > 0 && current_display != nullptr)
    {
		current_display->with_palette(current_palette)
            ->resize(static_cast<size_t>(container_width), static_cast<size_t>(container_height));
	}
}

void Window::draw (HDC hdc, const RECT &update_rect) {

    if (current_display == nullptr || char_width <= 0 || char_height <= 0)
    {
        return;
    }

    HFONT hOldFont = (HFONT) SelectObject (hdc, hFont);

    SetBkMode (hdc, OPAQUE);
    int current_fg = -1, current_bg = -1;
    std::wstring current_ln = L"";

    // The update region is rectangular, so all character cells intersecting it
    // must be redrawn: compute their row/column range, no per-cell checks needed
    int first_row = update_rect.top / char_height;
    int first_col = update_rect.left / char_width;
    int last_row = (update_rect.bottom + char_height - 1) / char_height;
    int last_col = (update_rect.right + char_width - 1) / char_width;

    // The client area may not be an exact multiple of the character size, so
    // the rectangle can reach past the buffer: clamp the range to it
    int buffer_rows = static_cast<int>(current_display->data.size ());
    if (first_row < 0) first_row = 0;
    if (first_col < 0) first_col = 0;
    if (first_row > buffer_rows) first_row = buffer_rows;
    if (last_row > buffer_rows) last_row = buffer_rows;

    // Helper to draw the batch and reset
    auto flush_batch = [&] (int x_start, int y_start, std::wstring &str) {
        if (!str.empty ()) {
            TextOutW (hdc, x_start * char_width, y_start * char_height, str.c_str (), static_cast<int>(str.length ()));
            str.clear ();
        }
    };

    for (int y = first_row; y < last_row; ++y) {
        // Reset row tracking for every new line
        int row_start_x = first_col;

        int row_last_col = static_cast<int>(current_display->data[y].size ());
        if (row_last_col > last_col)
        {
            row_last_col = last_col;
        }

        for (int x = first_col; x < row_last_col; ++x) {

            const Character &ch = current_display->data[y][x];
            int incoming_fg = ch.fg_color;
            int incoming_bg = ch.bg_color;

            if (ch.palette_color != -1) {
                auto entry = current_palette->get_entry (ch.palette_color);
                incoming_fg = entry.foreground_color;
                incoming_bg = entry.background_color;
            }

            // If color changes
            if (incoming_fg != current_fg || incoming_bg != current_bg) {
                // 1. Flush the previous color block
                flush_batch (row_start_x, y, current_ln);

                // 2. Apply new colors
                current_fg = incoming_fg;
                current_bg = incoming_bg;
                SetTextColor (hdc, current_fg);
                SetBkColor (hdc, current_bg);

                // 3. Start new block at current X
                row_start_x = x;
            }

            current_ln += ch.value;
        }

        // End of row: Flush whatever is left in the current line
        flush_batch (row_start_x, y, current_ln);

        // Reset color state to force a refresh on the next row
        // (prevents color bleeding if rows have different starting colors)
        current_fg = -1;
        current_bg = -1;
    }

    // The text cursor: in insert mode a bar of the default foreground color
    // occupying the lower 1/8 of the character cell under the cursor, in
    // overwrite mode the character under the cursor redrawn in the highlight
    // variant of its color; drawn only when it is visible, its blink phase is
    // "on" and it lies inside the invalidated region
    if (current_display->is_cursor_visible && current_display->cursor_blink)
    {
        const Pos &cp = current_display->cursor_position;

        if (cp.x >= first_col && cp.x < last_col && cp.y >= first_row && cp.y < last_row)
        {
            if (current_display->is_cursor_overwrite)
            {
                if (cp.y >= 0 && cp.y < (int) current_display->data.size ()
                    && cp.x >= 0 && cp.x < (int) current_display->data[cp.y].size ())
                {
                    const Character &ch = current_display->data[cp.y][cp.x];
                    auto entry = current_palette->get_entry (Palette::Default_color);

                    if (ch.palette_color != -1)
                    {
                        entry = current_palette->get_entry (ch.palette_color);
                    }
                    else
                    {
                        // The text drawn with a palette color stores the
                        // resolved colors, so the entry it came from is found
                        // by matching them
                        for (auto &candidate : current_palette->colors)
                        {
                            if (candidate.foreground_color == ch.fg_color
                                && candidate.background_color == ch.bg_color)
                            {
                                entry = candidate;
                                break;
                            }
                        }
                    }

                    SetTextColor (hdc, entry.highlight_foreground_color);
                    SetBkColor (hdc, entry.highlight_background_color);

                    std::wstring text { ch.value };
                    RECT cell_rect
                    {
                        cp.x * char_width,
                        cp.y * char_height,
                        (cp.x + 1) * char_width,
                        (cp.y + 1) * char_height
                    };

                    // The glyph is clipped to its own cell, so the highlighted
                    // cursor cannot leave pixels in the neighboring cells
                    ExtTextOutW (hdc, cp.x * char_width, cp.y * char_height, ETO_OPAQUE | ETO_CLIPPED, &cell_rect, text.c_str (), 1, nullptr);
                }
            }
            else
            {
                RECT cursor_rect
                {
                    cp.x * char_width,
                    cp.y * char_height + char_height - char_height / 8,
                    (cp.x + 1) * char_width,
                    (cp.y + 1) * char_height
                };

                HBRUSH brush = CreateSolidBrush (current_palette->get_entry (Palette::Default_color).foreground_color);
                FillRect (hdc, &cursor_rect, brush);
                DeleteObject (brush);
            }
        }
    }

    SelectObject (hdc, hOldFont);
}

// Invalidate the minimal window rectangle that covers all the characters of
// the current display marked as modified, then clear the flags; the characters
// are actually drawn by the WM_PAINT handler
void Window::invalidate_modified ()
{
	if (current_display == nullptr || char_width <= 0 || char_height <= 0)
	{
		return;
	}

	// The bounds of the modified area, in character cells
	int first_col = INT_MAX, first_row = INT_MAX;
	int last_col = -1, last_row = -1;

	for (int y = 0; y < static_cast<int>(current_display->data.size ()); ++y)
	{
		auto &row = current_display->data[y];

		for (int x = 0; x < static_cast<int>(row.size ()); ++x)
		{
			if (!row[x].modified)
			{
				continue;
			}

			if (x < first_col) first_col = x;
			if (y < first_row) first_row = y;
			if (x + 1 > last_col) last_col = x + 1;
			if (y + 1 > last_row) last_row = y + 1;
		}
	}

	if (first_col >= last_col)
	{
		// No character has been modified - nothing to redraw
		return;
	}

	// The modified area in pixels
	RECT update_rect
	{
		first_col * char_width,
		first_row * char_height,
		last_col * char_width,
		last_row * char_height
	};

	InvalidateRect (hwnd, &update_rect, FALSE);

	// The flags are cleared after the invalidation, so the characters changed
	// by the next operation are collected into a fresh rectangle
	for (auto &row : current_display->data)
	{
		for (auto &ch : row)
		{
			ch.modified = false;
		}
	}
}

} // namespace Wenv::Display
