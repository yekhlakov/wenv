#include <Windows.h>
#include <algorithm>
#include <iterator>
#include <regex>
#include <string>
#include <vector>
#include "../../display/Display.h"
#include "../../display/Window.h"
#include "../../display/Palette.h"
#include "../../maxy/strings.h"
#include "../../Context.h"
#include "../FuncMenu/FuncMenu.h"
#include "Colorizer.h"
#include "File.h"
#include "FileEditor.h"
#include "SearchPopup.h"

namespace Wenv::Apps
{

void toggle_editing_mode (::Wenv::Context *context)
{
	if (context == nullptr)
	{
		return;
	}

	// The flag is stored in the editor context; a file that has just been
	// opened is viewed, not edited
	auto is_editing = context->get<bool> ("is_editing", [] () { return new bool { false }; });

	*is_editing = !*is_editing;

	// Every switch between viewing and editing starts over in the insert mode
	auto overwrite_mode = context->get<bool> ("overwrite-mode", [] () { return new bool { false }; });

	*overwrite_mode = false;
}

void clear_undo (::Wenv::Context *context)
{
	if (context == nullptr)
	{
		return;
	}

	// The focused app is stored as its base type, the editor is recognized
	// by the dynamic type
	auto app = context->get<App> ("focused-app");
	auto editor = dynamic_cast<FileEditor *> (app);

	if (editor != nullptr)
	{
		editor->clear_undo ();
	}
}

// The file editor app of the given display, null when it is absent
static FileEditor * get_editor_app (::Wenv::Display::Display *display)
{
	auto ctx = display != nullptr ? display->get_context ("file-editor") : nullptr;

	return ctx == nullptr ? nullptr : dynamic_cast<FileEditor *> (ctx->get<App> ("focused-app"));
}

// Proceed with the action that requested the guard modal: exit the editor
// or switch it to the viewing mode; the changes are dropped either way
static void guard_proceed (::Wenv::Display::Display *display)
{
	auto ctx = display != nullptr ? display->get_context ("file-editor") : nullptr;

	if (ctx == nullptr)
	{
		return;
	}

	// The changes do not survive the action
	clear_undo (ctx);

	// The action remembered by the guard modal
	auto action = ctx->get<std::string> ("guard-action");

	if (action == nullptr)
	{
		return;
	}

	if (*action == "exit")
	{
		editor_exit (display, ctx);
	}
	else if (*action == "view")
	{
		toggle_editing_mode (ctx);
	}
}

// The "Save the changes" button: the saving is followed by the action that
// requested the guard
static void guard_save (::Wenv::Display::Display *display)
{
	auto editor = get_editor_app (display);

	if (editor != nullptr)
	{
		editor->save_changes ();
	}

	guard_proceed (display);
}

// The "Discard the changes" button: the changes are reverted by applying
// the whole undo stack and the action that requested the guard proceeds
static void guard_discard (::Wenv::Display::Display *display)
{
	auto editor = get_editor_app (display);

	if (editor != nullptr)
	{
		editor->discard_changes ();
	}

	guard_proceed (display);
}

void editor_toggle_editing (::Wenv::Display::Display *display, ::Wenv::Context *context)
{
	if (context == nullptr)
	{
		return;
	}

	auto is_editing = context->get<bool> ("is_editing", [] () { return new bool { false }; });
	auto pending = context->get<bool> ("pending-changes", [] () { return new bool { false }; });

	// Leaving the editing mode with unsaved changes asks what to do with
	// them first
	if (*is_editing && *pending)
	{
		auto editor = get_editor_app (display);

		if (editor != nullptr)
		{
			editor->show_guard_modal ("view");
			return;
		}
	}

	toggle_editing_mode (context);
	clear_undo (context);
}

void editor_exit (::Wenv::Display::Display *display, ::Wenv::Context *context)
{
	auto pending = context != nullptr
		? context->get<bool> ("pending-changes", [] () { return new bool { false }; })
		: nullptr;

	// Closing the editor with unsaved changes asks what to do with them
	// first
	if (pending != nullptr && *pending)
	{
		auto editor = get_editor_app (display);

		if (editor != nullptr)
		{
			editor->show_guard_modal ("exit");
			return;
		}
	}

	// No changes or no editor to ask: the changes are dropped and the
	// editor display is closed
	clear_undo (context);

	// The selection is not kept across the closed files: opening the file
	// again starts with none
	auto editor = get_editor_app (display);

	if (editor != nullptr)
	{
		editor->clear_selection ();
	}

	if (display == nullptr || display->window == nullptr)
	{
		return;
	}

	display->window->close_current_display ();
}

// The F2 command of the editor: save the current content of the file
// without touching the undo stack; only the editing mode saves
void editor_save (::Wenv::Display::Display *display, ::Wenv::Context *context)
{
	if (context == nullptr || !*context->get<bool> ("is_editing", [] () { return new bool { false }; }))
	{
		return;
	}

	auto editor = get_editor_app (display);

	if (editor != nullptr)
	{
		editor->save_changes ();
	}
}

// The Shift+F2 command of the editor: show the "Save as" modal; only the
// editing mode saves
void editor_save_as (::Wenv::Display::Display *display, ::Wenv::Context *context)
{
	if (context == nullptr || !*context->get<bool> ("is_editing", [] () { return new bool { false }; }))
	{
		return;
	}

	auto editor = get_editor_app (display);

	if (editor != nullptr)
	{
		editor->show_save_as_modal ();
	}
}

// The F8 command of the editor: reinterpret the file content in the selected
// encoding without touching the file on disk
void editor_switch_encoding (::Wenv::Display::Display *display, int code_page)
{
	auto editor = get_editor_app (display);

	if (editor != nullptr)
	{
		editor->switch_encoding (code_page);
	}
}

// The Alt+F8 command of the editor: change the encoding of the content,
// losing the characters the selected encoding cannot represent
void editor_change_encoding (::Wenv::Display::Display *display, int code_page)
{
	auto editor = get_editor_app (display);

	if (editor != nullptr)
	{
		editor->change_encoding (code_page);
	}
}

std::wstring editor_full_path (::Wenv::Context *context)
{
	// No target or working directory - no file is being edited
	auto target = context != nullptr ? context->get<std::wstring> ("edit-target") : nullptr;
	auto pwd = context != nullptr ? context->get<std::wstring> ("edit-pwd") : nullptr;

	if (target == nullptr || target->empty () || pwd == nullptr || pwd->empty ())
	{
		return {};
	}

	auto full_path = *pwd;

	if (full_path.back () != L'\\' && full_path.back () != L'/')
	{
		full_path += L"\\";
	}

	full_path += *target;

	return full_path;
}

// The F4 command of the editor: switch the view between the text and the hex
// representation of the file. Nothing is written and no edit is made: the
// modes only differ in the way the same file is displayed
void editor_toggle_hex_mode (::Wenv::Display::Display *display, ::Wenv::Context *context)
{
	if (context == nullptr || display == nullptr || display->get_persistent_context () == nullptr)
	{
		return;
	}

	auto full_path = editor_full_path (context);

	// No file is being viewed
	if (full_path.empty ())
	{
		return;
	}

	// The mode is remembered per file the way the viewport position is, so
	// reopening the file shows it the same way again
	auto key = std::string { "hex-mode:" } + maxy::strings::wchartoutf8 (full_path);
	auto hex_mode = display->get_persistent_context ()->get<bool> (key, [] () { return new bool { false }; });

	*hex_mode = !*hex_mode;
}

// The lexicographic order of the (line, pos) positions of the file
static bool pos_less (int line_a, int pos_a, int line_b, int pos_b)
{
	return line_a != line_b ? line_a < line_b : pos_a < pos_b;
}

// Advance a raw byte cursor and its matching display column to the target raw
// byte offset. The display column follows the same tab/UTF-8 rules as the tab
// expansion: a tab advances to the next tab stop and a UTF-8 sequence advances
// by one wchar (or two for a non-BMP code point)
static void advance_display_col (const std::string &raw, int tab_width, int &raw_cursor, int &display_col, int target_raw)
{
	auto raw_len = (int) raw.size ();
	auto target = min (target_raw, raw_len);

	while (raw_cursor < target)
	{
		auto c = (unsigned char) raw[raw_cursor];

		if (c == '\t')
		{
			display_col += tab_width - (display_col % tab_width);
			raw_cursor++;
		}
		else
		{
			auto step = utf8_char_length ((char) c);

			if (raw_cursor + step > raw_len)
			{
				step = raw_len - raw_cursor;
			}

			// BMP code points produce one wchar; non-BMP produce a surrogate pair
			display_col += c >= 0xF0 ? 2 : 1;
			raw_cursor += step;
		}
	}

	// Positions beyond the raw line end occupy one cell each
	if (target_raw > raw_len)
	{
		display_col += target_raw - max (raw_cursor, raw_len);
		raw_cursor = target_raw;
	}
}

// Overdraw the characters of the given line covered by the color ranges with
// the colors the colorizer assigned to them; the characters outside the ranges
// keep the default color. The ranges keep the byte positions of the raw line,
// so they are converted to the display columns of the tab-expanded one. The
// default color is restored before returning
static void draw_color_ranges (
	::Wenv::Display::Display *display,
	const ::Wenv::Display::Rect &area,
	int row_y,
	int left,
	const std::string &raw,
	const std::wstring &expanded,
	const std::vector<Colorizers::ColorRange> &ranges,
	int tab_width)
{
	int raw_cursor = 0;
	int display_col = 0;

	for (const auto &range : ranges)
	{
		if (range.length <= 0)
		{
			continue;
		}

		// The visible part of the range in the display columns of the line
		advance_display_col (raw, tab_width, raw_cursor, display_col, range.start);
		auto from = display_col;
		advance_display_col (raw, tab_width, raw_cursor, display_col, range.start + range.length);
		auto to = display_col;

		// The ranges are in order: once a range starts past the visible window
		// the rest of them are past it too
		if (from >= left + area.width)
		{
			break;
		}

		from = max (from, left);
		to = min (to, left + area.width);
		to = min (to, (int) expanded.size ());

		if (to <= from)
		{
			continue;
		}

		display->with_color (range.color);

		::Wenv::Display::Rect band { area.x + from - left, row_y, to - from, 1 };

		display->print_line (band, expanded.substr (from, to - from), display->PF_TOP | display->PF_LEFT);
	}

	display->with_color (::Wenv::Display::Palette::Default_color);
}

// Overdraw the characters of the given line covered by the selected range
// with the selected color variant of each character color: the text keeps
// its default color, the tab arrows and the trailing space dots keep their
// dark one. The range may point in either direction (the end may precede
// the beginning while the selection is being made), so the covered band is
// taken between its outermost positions. The default color is restored
// before returning
static void draw_selected_band (
	::Wenv::Display::Display *display,
	const ::Wenv::Display::Rect &area,
	int row_y,
	int left,
	File *file,
	int line,
	const std::wstring &expanded,
	const std::vector<std::pair<int, int>> &tab_spans,
	int tab_width,
	int trailing_start,
	const SelectedRange &range)
{
	// The range oriented from the earlier position to the later one
	auto from_line = range.start_line;
	auto from_pos = range.start_pos;
	auto to_line = range.end_line;
	auto to_pos = range.end_pos;

	if (pos_less (to_line, to_pos, from_line, from_pos))
	{
		std::swap (from_line, to_line);
		std::swap (from_pos, to_pos);
	}

	// The line carries no part of the range
	if (line < from_line || line > to_line)
	{
		return;
	}

	// The part of the range falling on this line, in the display columns of
	// the tab-expanded text; a line between the range ends is covered whole
	auto band_from = from_line == line ? file_line_display_pos (file, line, from_pos, tab_width) : 0;
	auto band_to = to_line == line ? file_line_display_pos (file, line, to_pos, tab_width) : (int) expanded.size ();

	// Only the part visible in the viewport is drawn, and only where the
	// line has characters (the selected newlines have nothing to show on)
	auto from = max (band_from, left);
	auto to = min (band_to, left + area.width);
	auto text_to = min (to, (int) expanded.size ());

	if (text_to <= from)
	{
		return;
	}

	// The characters are printed again in the selected variant of their own
	// color; the spaces the expansion of the selected tabs consists of are
	// drawn over as well
	display->with_color (::Wenv::Display::Palette::Default_color, ::Wenv::Display::Palette::Variant_selected);

	::Wenv::Display::Rect band
	{
		area.x + from - left,
		row_y,
		text_to - from,
		1
	};

	display->print_line
	(
		band,
		expanded.substr (from, text_to - from),
		display->PF_TOP | display->PF_LEFT | display->PF_ERASE_BACKGROUND
	);

	// The tab arrows and the trailing space dots within the band keep their
	// dark color (in its selected variant)
	display->with_color (::Wenv::Display::Palette::Dark_element_color, ::Wenv::Display::Palette::Variant_selected);

	for (const auto &[pos, len] : tab_spans)
	{
		if (pos >= from && pos < text_to)
		{
			display->print_char (area.x + pos - left, row_y, L'\u2192');
		}
	}

	if (trailing_start >= 0)
	{
		for (int col = max (from, trailing_start); col < text_to; col++)
		{
			display->print_char (area.x + col - left, row_y, L'\u00B7');
		}
	}

	display->with_color (::Wenv::Display::Palette::Default_color);
}

void FileEditor::draw (::Wenv::Display::Display &display, const std::string &path, ::Wenv::Display::Rect client_area)
{
	App::draw (display, path, client_area);

	if (current_context == nullptr)
	{
		return;
	}

	redraw (path);
}

void FileEditor::redraw (const std::string &path)
{
	auto full_path = get_full_path ();

	if (full_path.empty ())
	{
		return;
	}

	auto file = get_file ();
	auto viewed_path = get_viewed_path ();

	if (file == nullptr || viewed_path == nullptr || *viewed_path != full_path)
	{
		// The byte-level undo operations describe the content of the
		// previous file and cannot be applied to another one
		bool had_raw_undo = std::any_of (undo_stack.begin (), undo_stack.end (),
			[] (const UndoOperation &op) { return op.type == UndoType::raw; });

		// A different file was requested - load it with its remembered encoding
		hex_editing_active = false;
		hex_view.set_buffer_source (nullptr);
		hex_cursor = 0;
		hex_cursor_text = false;
		hex_cursor_digit = 0;

		file = new File { full_path, current_display->get_persistent_context () };

		current_context->set ("file", file);
		current_context->set ("viewed-path", new std::wstring { full_path });

		if (had_raw_undo)
		{
			undo_stack.clear ();
			saved_undo_stack_size = 0;
			update_pending_changes ();
		}

		// The selections are not kept across the opened files: opening the
		// file again starts with none
		search_matches.clear ();
		search_current = -1;
		clear_selection ();
		hex_view.clear_selection ();
	}

	// The tab width is a persistent setting, shared by the editor and its
	// status bar; the file re-measures the content when it changes
	auto tab_width = *get_tab_width (current_display->get_persistent_context ());

	file->set_tab_width (tab_width);

	auto area = get_client_area (path);

	// The editing mode state and the hex view flag of the file
	auto is_editing = get_is_editing ();
	auto hex_mode = get_file_hex_mode (full_path);

	// The func menu commands follow the mode of the editor
	update_func_menu (*is_editing, *hex_mode);

	// The hex view shows the original bytes of the file instead of the text:
	// it draws its own table and shares the func menu and the status bar
	// with the text mode
	if (*hex_mode)
	{
		draw_hex_view (path, full_path, area, file);
		return;
	}

	// Returning to the text view ends the hex editing, decoding the edited
	// bytes back into the lines the text view shows
	if (hex_editing_active)
	{
		end_hex_editing (file);
	}

	// Returning to the text view drops the selection of the hex view
	if (hex_shown)
	{
		hex_view.clear_selection ();
		hex_shown = false;
	}

	// Store position in persistent context per file, keyed by full path
	auto top = get_file_top_line (full_path);
	auto left = get_file_left_column (full_path);

	// The text view has no bytes to read from the file: the hex view handle
	// is closed until it is shown again
	hex_view.close ();

	// Load more data if the viewport is near the end of loaded content
	file->ensure_loaded (*top, area.height);

	// Clamp the visible window to the content
	clamp_viewport (file, top, left, area.width, area.height);

	auto line_count = file->get_line_count ();

	// The overwrite mode state and the per-file cursor position
	auto overwrite_mode = get_overwrite_mode ();
	auto cursor_line = get_file_cursor_line (full_path);
	auto cursor_pos = get_file_cursor_pos (full_path);

	// The display position of the cursor within its line. The cursor is kept
	// in the raw (before the tab expansion) coordinates of the file, and a tab
	// under the cursor is displayed at the beginning of its expansion
	auto cursor_display_pos = 0;

	if (*is_editing)
	{
		cursor_display_pos = file_line_display_pos (file, *cursor_line, *cursor_pos, tab_width);

		// The viewport follows the cursor: when the cursor is outside the
		// visible portion, the viewport is shifted so that the cursor stands
		// at the corresponding edge of it
		if (*cursor_line < *top)
		{
			*top = *cursor_line;
		}

		if (*cursor_line >= *top + area.height)
		{
			*top = *cursor_line - area.height + 1;
		}

		if (cursor_display_pos < *left)
		{
			*left = cursor_display_pos;
		}

		if (cursor_display_pos >= *left + area.width)
		{
			*left = cursor_display_pos - area.width + 1;
		}
	}

	// The end-of-file marker is shown when the whole file has been loaded: on
	// the empty line after the content when the file ends with a newline (the
	// loader keeps it as the trailing empty line), past the content of the
	// last line otherwise
	int eof_line = -1;
	int eof_col = 0;

	if (line_count != UNKNOWN_LINE_COUNT)
	{
		if (file->lines.empty ())
		{
			eof_line = 0;
		}
		else
		{
			eof_line = (int) file->lines.size () - 1;

			if (!file->lines.back ().raw_data.empty ())
			{
				eof_col = (int) expand_tabs (file->lines.back ().raw_data, tab_width).first.size ();
			}
		}
	}

	int ln = *top;
	auto it = file->lines.begin ();
	std::advance (it, min (*top, (int) file->lines.size ()));

	// Set the default color
	current_display->with_color (::Wenv::Display::Palette::Default_color);

	for (int row = 0; row < area.height; row++)
	{
		::Wenv::Display::Rect r = area;
		r.y += row;
		r.height = 1;

		std::wstring expanded;
		std::vector<std::pair<int, int>> tab_spans;
		const std::vector<Colorizers::ColorRange> *ranges = nullptr;
		const std::string *raw_data = nullptr;
		if (ln < (int) file->lines.size ())
		{
			raw_data = &it->raw_data;
			auto result = expand_tabs (it->raw_data, tab_width);
			expanded = std::move (result.first);
			tab_spans = std::move (result.second);
			ranges = &it->ranges;
			++it;
		}

		ln++;

		auto s = *left < (int) expanded.size ()
			? expanded.substr ((size_t) *left)
			: std::wstring {};

		bool truncated = (int) s.size () > area.width && area.width > 1;

		if (s.empty ())
		{
			s = L"";
			truncated = false;
		}

		current_display->print_line
		(
			r,
			s,
			current_display->PF_TOP | current_display->PF_LEFT | current_display->PF_ERASE_BACKGROUND
		);

		// The colorized ranges are drawn over the default-colored text; the
		// text mode only draws them, the hex view shows the raw bytes instead
		if (ranges != nullptr && raw_data != nullptr)
		{
			draw_color_ranges (current_display, area, r.y, *left, *raw_data, expanded, *ranges, tab_width);
		}

		bool drew_dark = false;

		// The display column the trailing spaces of the line start at; -1
		// when the line has none (the dots are drawn for them)
		int trailing_start = -1;

		// Draw trailing spaces as middle dots
		if (!expanded.empty ())
		{
			auto last_non_space = expanded.find_last_not_of (L' ');

			// An all-whitespace line is all trailing spaces
			trailing_start = last_non_space == std::wstring::npos ? 0 : (int) last_non_space + 1;
			int trailing_count = (int) expanded.size () - trailing_start;

			if (trailing_count > 0)
			{
				current_display->with_color (::Wenv::Display::Palette::Dark_element_color);
				drew_dark = true;

				for (int i = 0; i < trailing_count; i++)
				{
					int screen_x = trailing_start + i - *left;
					if (screen_x >= 0 && screen_x < area.width)
					{
						current_display->print_char (area.x + screen_x, r.y, L'\u00B7');
					}
				}
			}
		}

		// Draw tab markers in a separate pass using stored spans
		if (tab_spans.size() > 0)
		{
			if (!drew_dark)
			{
				current_display->with_color (::Wenv::Display::Palette::Dark_element_color);
				drew_dark = true;
			}
			for (auto &[pos, len] : tab_spans)
			{
				int screen_x = pos - *left;
				int vis_start = max (0, screen_x);
				int vis_end = min (area.width, screen_x + len);
				int vis_width = vis_end - vis_start;

				if (vis_width > 0)
				{
					::Wenv::Display::Rect tab_rect;
					tab_rect.x = area.x + vis_start;
					tab_rect.y = r.y;
					tab_rect.width = vis_width;
					tab_rect.height = 1;

					current_display->print_line
					(
						tab_rect,
						L"\u2192",
						current_display->PF_LEFT | current_display->PF_VCENTER | current_display->PF_ERASE_BACKGROUND
					);
				}
			}
		}

		// The end-of-file marker past the content of the last line
		if (area.width > 0 && *top + row == eof_line)
		{
			auto marker_screen_x = eof_col - *left;

			if (marker_screen_x < area.width)
			{
				auto marker = std::wstring { L"<EOF>" };

				// Only the visible part of the marker is drawn
				if (marker_screen_x < 0)
				{
					marker = marker.substr ((size_t) -marker_screen_x);
					marker_screen_x = 0;
				}

				marker = marker.substr (0, min ((int) marker.size (), area.width - marker_screen_x));

				if (!drew_dark)
				{
					current_display->with_color (::Wenv::Display::Palette::Dark_element_color);
					drew_dark = true;
				}

				current_display->print_line (area.x + marker_screen_x, r.y, marker);
			}
		}

		// Colorize the truncation ellipsis with the active palette color
		if (truncated)
		{
			current_display->with_color (::Wenv::Display::Palette::Active_element_color);
			current_display->print_char (area.x + area.width - 1, r.y, L'\u2026');
		}

		if (drew_dark || truncated)
		{
			// Return the default color if we've changed it to some other color previously
			current_display->with_color (::Wenv::Display::Palette::Default_color);
		}

		// The characters covered by the selected ranges are drawn over with
		// the selected variants of their own colors
		for (const auto &range : selected_ranges)
		{
			draw_selected_band (current_display, area, r.y, *left, file, ln - 1, expanded, tab_spans, tab_width, trailing_start, range);
		}
	}

	// The text cursor is hidden in the viewing mode; in the editing mode it is
	// shown at the position computed from the cursor position in the file and
	// the currently visible portion of it. The overwrite mode highlights the
	// whole character under it
	current_display->is_cursor_visible = *is_editing;
	current_display->is_cursor_overwrite = *is_editing && *overwrite_mode;

	if (*is_editing)
	{
		current_display->cursor_position =
		{
			area.x + cursor_display_pos - *left,
			area.y + *cursor_line - *top
		};
	}

	// Update the status bar
	auto status = get_status_bar ();
	if (status != nullptr)
	{
		status->with_context (current_context)->redraw (path);
	}
}

void FileEditor::update_func_menu (bool is_editing, bool hex_mode)
{
	auto commands = current_context->get<std::vector<FuncMenuCommand>> ("func_menu.default");

	if (commands != nullptr)
	{
		if (hex_mode)
		{
			// The hex view keeps its own commands: F4 switches back to the
			// text view, the F2 saving and the F6 mode switch exist in the
			// editing mode, the encoding choice and the exit stay
			(*commands)[1].name = is_editing ? L"Save" : L"";
			(*commands)[2].name = L"";
			(*commands)[3].name = L"Text";
			(*commands)[5].name = is_editing ? L"View" : L"Edit";

			// The search works over the text lines, not the raw bytes
			(*commands)[6].name = L"";
		}
		else
		{
			// The F2 "Save" command is shown only while editing (a viewed
			// file has nothing to save), the F6 command offers the mode it
			// would switch to and the F4 command offers the hex view
			(*commands)[1].name = is_editing ? L"Save" : L"";
			(*commands)[2].name = L"TabSz";
			(*commands)[3].name = L"Hex";
			(*commands)[5].name = is_editing ? L"View" : L"Edit";
			(*commands)[6].name = L"Search";
		}
	}

	auto alt_commands = current_context->get<std::vector<FuncMenuCommand>> ("func_menu.alt");

	if (alt_commands != nullptr && alt_commands->size () > 7)
	{
		// The destructive Alt+F8 "ChgEnc" command exists in the editing
		// mode of either view
		(*alt_commands)[7].name = is_editing ? L"ChgEnc" : L"";
	}

	auto shift_commands = current_context->get<std::vector<FuncMenuCommand>> ("func_menu.shift");

	if (shift_commands != nullptr && shift_commands->size () > 1)
	{
		// The same holds for the Shift+F2 "SaveAs" command
		(*shift_commands)[1].name = is_editing ? L"SaveAs" : L"";
	}
}

bool FileEditor::is_hex_mode ()
{
	auto full_path = get_full_path ();

	return !full_path.empty () && current_display != nullptr && *get_file_hex_mode (full_path);
}

int FileEditor::search_run (const std::wstring &pattern, bool case_insensitive)
{
	auto file = get_file ();

	// An empty pattern has nothing to search for: the selection is dropped
	if (file == nullptr || pattern.empty ())
	{
		search_clear ();
		return 0;
	}

	std::wregex regex;

	try
	{
		// The lines of the file are searched as the lines of one text: the
		// anchors match at every line boundary
		auto flags = std::regex_constants::ECMAScript | std::regex_constants::multiline;

		if (case_insensitive)
		{
			flags |= std::regex_constants::icase;
		}

		regex = std::wregex { pattern, flags };
	}
	catch (const std::regex_error &)
	{
		// A broken regex leaves the current matches and the selection alone
		return -1;
	}

	// The search spans the whole file: the remaining content is loaded
	file->load_all ();

	// The whole content as one text, the lines separated by newline
	// characters; the wide offset of the start of every line is remembered
	std::wstring text;
	std::vector<size_t> line_starts;
	std::vector<int> wide_lengths;

	for (auto it = file->lines.begin (); it != file->lines.end (); ++it)
	{
		line_starts.push_back (text.size ());

		auto wide = maxy::strings::utf8towchar (it->raw_data);
		wide_lengths.push_back ((int) wide.size ());
		text += wide;

		if (std::next (it) != file->lines.end ())
		{
			text += L'\n';
		}
	}

	// The wide offset in the text mapped to the file position. The matches
	// are found in order, so the cursor walks the content only forward.
	int current_line = 0;
	int current_wide = 0;
	int current_byte = 0;
	auto line_it = file->lines.begin ();

	auto to_position = [&] (size_t offset, int *line, int *pos)
	{
		while (current_line + 1 < (int) line_starts.size () && offset >= line_starts[current_line + 1])
		{
			current_line++;
			current_wide = 0;
			current_byte = 0;
			++line_it;
		}

		// A match ending in the newline is clamped to the end of the line
		auto target = (int) (offset - line_starts[current_line]);
		target = min (target, wide_lengths[current_line]);

		while (current_wide < target && current_byte < (int) line_it->raw_data.size ())
		{
			auto length = utf8_char_length (line_it->raw_data[current_byte]);
			auto wide = maxy::strings::utf8towchar (line_it->raw_data.substr (current_byte, length));

			current_wide += (int) wide.size ();
			current_byte += length;
		}

		*line = current_line;
		*pos = current_byte;
	};

	search_matches.clear ();
	search_current = -1;

	for (std::wsregex_iterator match { text.begin (), text.end (), regex }, end; match != end; ++match)
	{
		auto length = (size_t) match->length ();

		// An empty match selects nothing
		if (length == 0)
		{
			continue;
		}

		SelectedRange range;
		to_position ((size_t) match->position (), &range.start_line, &range.start_pos);
		to_position ((size_t) match->position () + length, &range.end_line, &range.end_pos);

		// A match that has collapsed after the mapping selects nothing
		if (range.start_line == range.end_line && range.start_pos >= range.end_pos)
		{
			continue;
		}

		search_matches.push_back (range);
	}

	// Nothing found: the previous selection is dropped
	if (search_matches.empty ())
	{
		clear_selection ();
		return 0;
	}

	// The first match is selected and shown
	search_current = 0;
	selected_ranges.clear ();
	selected_ranges.push_back (search_matches.front ());
	selection_finalized = true;

	reveal_search_match ();

	return (int) search_matches.size ();
}

void FileEditor::search_step (int direction)
{
	// There is nothing to step through with less than two matches
	if (search_current < 0 || search_matches.size () < 2)
	{
		return;
	}

	auto count = (int) search_matches.size ();
	search_current = ((search_current + direction) % count + count) % count;

	selected_ranges.clear ();
	selected_ranges.push_back (search_matches[search_current]);
	selection_finalized = true;

	reveal_search_match ();
}

void FileEditor::search_select_all ()
{
	// No matches: there is nothing to select
	if (search_matches.empty ())
	{
		return;
	}

	selected_ranges = search_matches;
	selection_finalized = true;
}

void FileEditor::search_clear ()
{
	search_matches.clear ();
	search_current = -1;

	clear_selection ();
}

void FileEditor::reveal_search_match ()
{
	if (search_current < 0 || search_current >= (int) search_matches.size ())
	{
		return;
	}

	auto full_path = get_full_path ();
	auto path = get_focused_path ();
	auto file = get_file ();

	if (full_path.empty () || path == nullptr || file == nullptr || current_display == nullptr)
	{
		return;
	}

	auto range = search_matches[search_current];

	// The editing mode keeps the cursor on the match and the viewport
	// follows the cursor during the redraw
	if (*get_is_editing ())
	{
		auto cursor_line = get_file_cursor_line (full_path);
		auto cursor_pos = get_file_cursor_pos (full_path);

		*cursor_line = range.start_line;
		*cursor_pos = range.start_pos;

		return;
	}

	// The viewing mode scrolls the viewport to the match
	auto area = get_client_area (*path);
	auto top = get_file_top_line (full_path);
	auto left = get_file_left_column (full_path);
	auto height = max (area.height, 1);
	auto width = max (area.width, 1);

	if (range.start_line < *top)
	{
		*top = range.start_line;
	}

	if (range.start_line >= *top + height)
	{
		*top = range.start_line - height + 1;
	}

	auto tab_width = *get_tab_width (current_display->get_persistent_context ());
	auto display_pos = file_line_display_pos (file, range.start_line, range.start_pos, tab_width);

	if (display_pos < *left)
	{
		*left = display_pos;
	}

	if (display_pos >= *left + width)
	{
		*left = display_pos - width + 1;
	}

	*left = max (*left, 0);
	*top = max (*top, 0);
}

void FileEditor::draw_hex_view (const std::string &path, const std::wstring &full_path, ::Wenv::Display::Rect area, File *file)
{
	// Entering the hex view drops the selection of the text view: its
	// ranges belong to the text lines, not to the file bytes
	if (!hex_shown)
	{
		clear_selection ();
	}

	hex_shown = true;

	auto is_editing = get_is_editing ();

	// The hex viewport top line of the file
	auto hex_top = get_file_hex_top_line (full_path);

	if (*is_editing)
	{
		// The editing mode edits the raw bytes of the file in memory: the
		// content is serialized into its buffer and the table shows it
		if (!hex_editing_active)
		{
			begin_hex_editing (file);
		}

		hex_view.set_buffer_source (file);
		clamp_hex_cursor (file);

		auto visible_height = max (area.height, 1);
		auto cursor_line = (int) (max (hex_cursor, (std::int64_t) 0) / HexView::LINE_BYTES);

		// The viewport follows the cursor: when the cursor is outside the
		// visible portion, the viewport is shifted so that the cursor stands
		// at the corresponding edge of it
		if (cursor_line < *hex_top)
		{
			*hex_top = cursor_line;
		}

		if (cursor_line >= *hex_top + visible_height)
		{
			*hex_top = cursor_line - visible_height + 1;
		}

		*hex_top = max (*hex_top, 0);

		// The cursor may stand past the end of the content in the text
		// domain; the viewport still makes room for it
		auto line_count = max (hex_view.line_count (), cursor_line + 1);
		*hex_top = min (*hex_top, max (0, line_count - visible_height));

		hex_view.draw (*current_display, area, *hex_top, file);

		draw_hex_cursor (area, *hex_top, file);
	}
	else
	{
		// The viewing mode shows the same content the editing one works
		// with: the edited in-memory bytes once the hex editing has begun,
		// the original file bytes otherwise. The raw editing stays on, so
		// toggling back to the editing mode keeps the content and the undo
		// stack intact; leaving the hex view decodes the bytes back
		if (hex_editing_active && file != nullptr)
		{
			hex_view.set_buffer_source (file);
		}
		else
		{
			hex_view.set_buffer_source (nullptr);
			hex_view.ensure (full_path);
		}

		// The viewport is clamped to the hex lines of the shown content
		*hex_top = max (*hex_top, 0);
		*hex_top = min (*hex_top, max (0, hex_view.line_count () - area.height));

		hex_view.draw (*current_display, area, *hex_top, file);

		// The hex view has no cursor of its own
		current_display->is_cursor_visible = false;
		current_display->is_cursor_overwrite = false;
	}

	// Update the status bar
	auto status = get_status_bar ();
	if (status != nullptr)
	{
		status->with_context (current_context)->redraw (path);
	}
}

void FileEditor::begin_hex_editing (File *file)
{
	if (file == nullptr || hex_editing_active)
	{
		return;
	}

	// The undo operations of the text mode describe the text lines, not the
	// raw bytes, so they cannot be applied over the content once it is
	// edited byte by byte
	drop_undo_keep_pending ();

	file->begin_raw_editing ();

	hex_editing_active = true;
	hex_cursor = 0;
	hex_cursor_text = false;
	hex_cursor_digit = 0;

	clamp_hex_cursor (file);
}

void FileEditor::end_hex_editing (File *file)
{
	if (file == nullptr || !hex_editing_active)
	{
		return;
	}

	// The undo operations of the byte-level edits cannot be applied to the
	// text lines the content is decoded back into
	drop_undo_keep_pending ();

	file->end_raw_editing ();

	hex_editing_active = false;

	hex_view.set_buffer_source (nullptr);
	hex_view.clear_selection ();

	// The text cursor belonged to the line layout before the byte edits:
	// keep it within the rebuilt content
	clamp_positions_after_content_change ();
}

void FileEditor::drop_undo_keep_pending ()
{
	// The dropped operations cannot be undone anymore, but the edits they
	// describe stay in the content: the file keeps counting as changed
	bool pending = *get_pending_changes ();

	undo_stack.clear ();
	saved_undo_stack_size = pending ? -1 : 0;

	update_pending_changes ();
}

void FileEditor::clamp_hex_cursor (File *file)
{
	if (file == nullptr)
	{
		hex_cursor = 0;
		return;
	}

	hex_cursor = max (hex_cursor, (std::int64_t) 0);

	auto size = (std::int64_t) file->raw_buffer ().size ();

	if (!hex_cursor_text)
	{
		// The hex digits belong to the existing bytes only
		hex_cursor = size == 0 ? 0 : min (hex_cursor, size - 1);
		hex_cursor_digit = hex_cursor_digit == 0 ? 0 : 1;
		return;
	}

	// The text domain may point past the end of the content to allow the
	// input to pad it with zero bytes; the offsets inside the content are
	// snapped to a character boundary
	if (hex_cursor < size)
	{
		auto &raw = file->raw_buffer ();
		auto code_page = file->get_code_page ();

		if (code_page == 1200 || code_page == 1201)
		{
			hex_cursor -= hex_cursor % 2;
		}
		else if (code_page == 65001)
		{
			while (hex_cursor > 0 && hex_cursor < size
				&& ((unsigned char) raw[(size_t) hex_cursor] & 0xC0) == 0x80)
			{
				hex_cursor--;
			}
		}
	}
}

int FileEditor::hex_char_length (File *file, std::int64_t offset)
{
	if (file == nullptr)
	{
		return 1;
	}

	auto &raw = file->raw_buffer ();
	auto size = (std::int64_t) raw.size ();

	// Past the end every position holds a single padded byte
	if (offset < 0 || offset >= size)
	{
		return 1;
	}

	auto code_page = file->get_code_page ();

	if (code_page == 1200 || code_page == 1201)
	{
		// The utf-16 characters are aligned at the even byte boundaries
		return offset + 1 < size ? 2 : 1;
	}

	if (code_page == 65001)
	{
		auto length = utf8_char_length (raw[(size_t) offset]);

		return max (1, min (length, (int) (size - offset)));
	}

	return 1;
}

std::int64_t FileEditor::hex_prev_char (File *file, std::int64_t offset)
{
	offset = max (offset, (std::int64_t) 0);

	if (file == nullptr || offset == 0)
	{
		return 0;
	}

	auto &raw = file->raw_buffer ();

	// The positions past the end of the content hold no characters: the
	// padding cell just before this one is the previous position
	if (offset > (std::int64_t) raw.size ())
	{
		return offset - 1;
	}

	auto code_page = file->get_code_page ();

	if (code_page == 1200 || code_page == 1201)
	{
		return max ((std::int64_t) 0, offset - 2);
	}

	auto previous = (std::int64_t) (offset - 1);

	if (code_page == 65001)
	{
		// At most three continuation bytes may follow the lead byte
		auto steps = 0;

		while (previous > 0 && steps < 3
			&& ((unsigned char) raw[(size_t) previous] & 0xC0) == 0x80)
		{
			previous--;
			steps++;
		}
	}

	return previous;
}

void FileEditor::move_hex_cursor_vertical (File *file, int delta)
{
	if (file == nullptr)
	{
		return;
	}

	auto line_bytes = HexView::LINE_BYTES;
	auto line = hex_cursor / line_bytes;
	auto within = hex_cursor % line_bytes;

	// The movement stops at the first line rather than staying in place, so
	// a page up from the lines next to it still reaches the top
	auto new_line = max (line + delta, (std::int64_t) 0);

	auto size = (std::int64_t) file->raw_buffer ().size ();
	auto new_offset = new_line * line_bytes + within;

	if (!hex_cursor_text)
	{
		// The hex cursor cannot leave the existing bytes
		if (size == 0)
		{
			hex_cursor = 0;
		}
		else if (new_offset >= size)
		{
			hex_cursor = size - 1;
		}
		else
		{
			hex_cursor = new_offset;
		}
	}
	else
	{
		// The text cursor may go past the end of the content, where the
		// input pads it with zero bytes
		hex_cursor = new_offset;
	}
}

void FileEditor::move_hex_cursor_horizontal (File *file, int direction)
{
	if (file == nullptr)
	{
		return;
	}

	auto size = (std::int64_t) file->raw_buffer ().size ();
	auto line_bytes = HexView::LINE_BYTES;
	auto line = max (hex_cursor, (std::int64_t) 0) / line_bytes;
	auto line_start = line * line_bytes;

	// The number of the bytes the line holds
	auto content_from = min (line_start, size);
	auto line_bytes_here = (int) max ((std::int64_t) 0, min ((std::int64_t) line_bytes, size - content_from));

	// The positions past the end of the content are the zero padding the
	// input would create: they hold one placeholder cell each, so the
	// cursor walks them byte by byte instead of looking for characters
	if (hex_cursor_text && hex_cursor > size)
	{
		hex_cursor = max (size, hex_cursor + direction);
		return;
	}

	if (direction > 0)
	{
		if (!hex_cursor_text)
		{
			// The high digit then the low one of the same byte
			if (hex_cursor_digit == 0)
			{
				hex_cursor_digit = 1;
				return;
			}

			auto within = (int) (hex_cursor - line_start);

			// The next byte of the line
			if (within + 1 < line_bytes_here)
			{
				hex_cursor++;
				hex_cursor_digit = 0;
				return;
			}

			// The text characters of the line follow its hex digits
			hex_cursor_text = true;
			hex_cursor = line_start;
			return;
		}

		// The next text character: it may start in the following line when
		// the character under the cursor crosses the line boundary
		auto next = hex_cursor + hex_char_length (file, hex_cursor);

		if (next < size)
		{
			hex_cursor = next;
			return;
		}

		// The end of the content: the cursor stays just past it
		hex_cursor = size;
		return;
	}

	// The movement to the left
	if (!hex_cursor_text)
	{
		// The low digit then the high one of the same byte
		if (hex_cursor_digit == 1)
		{
			hex_cursor_digit = 0;
			return;
		}

		auto within = (int) (hex_cursor - line_start);

		if (within > 0)
		{
			hex_cursor--;
			hex_cursor_digit = 1;
			return;
		}

		// The previous line ends with its text characters
		if (line > 0)
		{
			auto previous_start = line_start - line_bytes;
			auto previous_bytes = (int) min ((std::int64_t) line_bytes, size - previous_start);

			hex_cursor_text = true;
			hex_cursor = previous_start + max (0, previous_bytes - 1);
			clamp_hex_cursor (file);
		}

		return;
	}

	// The previous text character of the line
	if (hex_cursor > line_start)
	{
		hex_cursor = hex_prev_char (file, hex_cursor);
		return;
	}

	// The hex digits of the line precede its text characters
	if (line_bytes_here > 0)
	{
		hex_cursor_text = false;
		hex_cursor = line_start + line_bytes_here - 1;
		hex_cursor_digit = 1;
		return;
	}

	// An empty line past the end of the content: the cursor goes to the
	// previous line
	if (line > 0)
	{
		auto previous_start = line_start - line_bytes;
		auto previous_bytes = (int) min ((std::int64_t) line_bytes, size - previous_start);

		hex_cursor = previous_start + max (0, previous_bytes - 1);
		hex_cursor_text = true;
		clamp_hex_cursor (file);
	}
}

void FileEditor::draw_hex_cursor (::Wenv::Display::Rect area, int hex_top, File *file)
{
	// The cursor cell is computed from the line it sits on and the column
	// of its domain
	auto line = (int) (max (hex_cursor, (std::int64_t) 0) / HexView::LINE_BYTES);
	auto within = (int) (max (hex_cursor, (std::int64_t) 0) % HexView::LINE_BYTES);

	auto x = hex_cursor_text
		? hex_view.text_column_x (area.x) + within
		: hex_view.hex_column_x (area.x) + HexView::hex_byte_column (within) + (hex_cursor_digit == 0 ? 0 : 1);

	auto y = area.y + line - hex_top;

	bool visible = x >= area.x && x < area.x + area.width
		&& y >= area.y && y < area.y + area.height;

	// There is no byte under the cursor in the hex domain of an empty file
	if (!hex_cursor_text && (file == nullptr || file->raw_buffer ().empty ()))
	{
		visible = false;
	}

	current_display->is_cursor_visible = visible;
	current_display->is_cursor_overwrite = !hex_cursor_text || *get_overwrite_mode ();

	if (visible)
	{
		current_display->cursor_position = { x, y };
	}
}

// The value of a typed hex digit key, or -1 for the others
static int hex_digit_value (unsigned int key)
{
	if (key >= '0' && key <= '9')
	{
		return (int) (key - '0');
	}

	if (key >= 'a' && key <= 'f')
	{
		return (int) (key - 'a') + 10;
	}

	if (key >= 'A' && key <= 'F')
	{
		return (int) (key - 'A') + 10;
	}

	return -1;
}

// Encode the typed characters in the encoding of the file; the line breaks
// become the newline bytes of the file
static std::string encode_hex_text (File *file, const std::wstring &text)
{
	std::string bytes;
	bool after_cr = false;

	for (auto ch : text)
	{
		if (ch == L'\r')
		{
			bytes += file->newline;
			after_cr = true;
		}
		else if (ch == L'\n')
		{
			if (!after_cr)
			{
				bytes += file->newline;
			}

			after_cr = false;
		}
		else
		{
			bytes += file->encode_text (std::wstring { ch });
			after_cr = false;
		}
	}

	return bytes;
}

void FileEditor::record_raw_undo (std::int64_t offset, std::string removed, std::string inserted)
{
	record_undo
	({
		.type = UndoType::raw,
		.raw_offset = (std::uint64_t) max (offset, (std::int64_t) 0),
		.raw_removed = std::move (removed),
		.raw_inserted = std::move (inserted),
		.raw_text = hex_cursor_text
	});
}

void FileEditor::type_hex_digit (File *file, int digit)
{
	if (file == nullptr || !hex_editing_active || hex_cursor_text)
	{
		return;
	}

	auto &raw = file->raw_buffer ();

	if (raw.empty ())
	{
		return;
	}

	auto offset = (size_t) min (max (hex_cursor, (std::int64_t) 0), (std::int64_t) raw.size () - 1);
	auto old = (unsigned char) raw[offset];
	auto value = (unsigned int) old;

	// The high digit keeps the low nibble of the byte and vice versa
	if (hex_cursor_digit == 0)
	{
		value = (value & 0x0F) | ((unsigned int) digit << 4);
	}
	else
	{
		value = (value & 0xF0) | (unsigned int) digit;
	}

	if (value != old)
	{
		auto inserted = std::string (1, (char) value);

		raw[offset] = (char) value;

		record_raw_undo ((std::int64_t) offset, std::string (1, (char) old), inserted);

		hex_view.clear_selection ();
	}

	// The high digit gives way to the low one; the low digit advances to the
	// next byte, wrapping from the end of a line to its beginning
	auto size = (std::int64_t) raw.size ();

	if (hex_cursor_digit == 0)
	{
		hex_cursor_digit = 1;
		return;
	}

	if (hex_cursor + 1 < size)
	{
		hex_cursor++;
		hex_cursor_digit = 0;
	}
	else
	{
		hex_cursor = size - 1;
		hex_cursor_digit = 1;
	}
}

bool FileEditor::insert_hex_text (File *file, const std::wstring &text)
{
	if (file == nullptr || !hex_editing_active || text.empty ())
	{
		return false;
	}

	auto bytes = encode_hex_text (file, text);

	if (bytes.empty ())
	{
		return false;
	}

	auto &raw = file->raw_buffer ();
	auto size = (std::int64_t) raw.size ();
	auto offset = max (hex_cursor, (std::int64_t) 0);

	auto insert_at = (size_t) min (offset, size);
	auto code_page = file->get_code_page ();
	auto utf16 = code_page == 1200 || code_page == 1201;

	// The cursor past the end of the content pads it with zero bytes up to
	// the place the input starts at; a Ucs-16 character also pads up to an
	// even boundary, so the characters stay aligned
	std::string inserted;

	if (offset > size)
	{
		inserted.assign ((size_t) (offset - size), '\0');
	}

	if (utf16 && insert_at % 2 != 0)
	{
		inserted += '\0';
	}

	inserted += bytes;

	raw.insert (insert_at, inserted);

	record_raw_undo ((std::int64_t) insert_at, {}, inserted);

	// The cursor stands just past the inserted text
	hex_cursor = (std::int64_t) insert_at + (std::int64_t) inserted.size ();
	hex_cursor_text = true;

	clamp_hex_cursor (file);
	hex_view.clear_selection ();

	return true;
}

void FileEditor::type_hex_char (File *file, const std::wstring &text)
{
	if (file == nullptr || text.empty ())
	{
		return;
	}

	auto overwrite = get_overwrite_mode ();

	// The insert mode, and every position past the end of the content,
	// insert the characters
	if (overwrite == nullptr || !*overwrite)
	{
		insert_hex_text (file, text);
		return;
	}

	auto &raw = file->raw_buffer ();
	auto size = (std::int64_t) raw.size ();
	auto offset = max (hex_cursor, (std::int64_t) 0);

	if (offset >= size)
	{
		insert_hex_text (file, text);
		return;
	}

	auto bytes = encode_hex_text (file, text);

	if (bytes.empty ())
	{
		return;
	}

	// The character under the cursor is replaced by the encoded input
	auto length = hex_char_length (file, offset);
	auto removed = raw.substr ((size_t) offset, (size_t) length);

	raw.erase ((size_t) offset, (size_t) length);
	raw.insert ((size_t) offset, bytes);

	record_raw_undo (offset, removed, bytes);

	hex_cursor = offset + (std::int64_t) bytes.size ();
	hex_cursor_text = true;

	clamp_hex_cursor (file);
	hex_view.clear_selection ();
}

bool FileEditor::hex_backspace (File *file)
{
	if (file == nullptr || !hex_editing_active || !hex_cursor_text)
	{
		return false;
	}

	auto &raw = file->raw_buffer ();
	auto size = (std::int64_t) raw.size ();

	// The cursor in the padding past the end of the content simply moves
	// back over the empty place
	if (hex_cursor > size)
	{
		hex_cursor--;
		clamp_hex_cursor (file);
		return true;
	}

	if (hex_cursor <= 0 || raw.empty ())
	{
		return false;
	}

	auto offset = min (hex_cursor, size);
	auto previous = hex_prev_char (file, offset);

	if (previous >= offset)
	{
		return false;
	}

	auto removed = raw.substr ((size_t) previous, (size_t) (offset - previous));

	raw.erase ((size_t) previous, (size_t) (offset - previous));

	record_raw_undo (previous, removed, {});

	hex_cursor = previous;
	hex_cursor_text = true;

	clamp_hex_cursor (file);
	hex_view.clear_selection ();

	return true;
}

bool FileEditor::hex_delete (File *file)
{
	if (file == nullptr || !hex_editing_active || !hex_cursor_text)
	{
		return false;
	}

	auto &raw = file->raw_buffer ();
	auto size = (std::int64_t) raw.size ();
	auto offset = max (hex_cursor, (std::int64_t) 0);

	if (offset >= size)
	{
		return false;
	}

	auto length = hex_char_length (file, offset);
	auto removed = raw.substr ((size_t) offset, (size_t) length);

	raw.erase ((size_t) offset, (size_t) length);

	record_raw_undo (offset, removed, {});

	clamp_hex_cursor (file);
	hex_view.clear_selection ();

	return true;
}

// Declared here, defined with the other text input helpers below
static bool typed_chars (unsigned int key, int modifiers, wchar_t *chars, int *converted);

bool FileEditor::handle_hex_edit_key (File *file, ::Wenv::Display::Rect area, unsigned int key, int modifiers)
{
	if (file == nullptr)
	{
		return false;
	}

	// The modifier flags of the control and the alt keys (see
	// Window::current_mods)
	constexpr int ctrl = 1;
	constexpr int alt = 4;

	// The undo applies and drops the last byte-level operation
	if ((modifiers & ctrl) && key == 'Z')
	{
		int unused_line = 0;
		int unused_pos = 0;

		if (!undo_last (&unused_line, &unused_pos))
		{
			return false;
		}

		clamp_hex_cursor (file);
		return true;
	}

	auto line_bytes = HexView::LINE_BYTES;
	auto size = (std::int64_t) file->raw_buffer ().size ();
	auto line_start = (max (hex_cursor, (std::int64_t) 0) / line_bytes) * line_bytes;
	auto line_bytes_here = (int) max ((std::int64_t) 0, min ((std::int64_t) line_bytes, size - line_start));

	if (key == VK_UP)
	{
		move_hex_cursor_vertical (file, -1);
	}
	else if (key == VK_DOWN)
	{
		move_hex_cursor_vertical (file, 1);
	}
	else if (key == VK_LEFT)
	{
		move_hex_cursor_horizontal (file, -1);
	}
	else if (key == VK_RIGHT)
	{
		move_hex_cursor_horizontal (file, 1);
	}
	else if (key == VK_PRIOR)
	{
		move_hex_cursor_vertical (file, -max (area.height, 1));
	}
	else if (key == VK_NEXT)
	{
		move_hex_cursor_vertical (file, max (area.height, 1));
	}
	else if (key == VK_HOME)
	{
		hex_cursor = (modifiers & ctrl) ? 0 : line_start;
		hex_cursor_digit = 0;
	}
	else if (key == VK_END)
	{
		if (modifiers & ctrl)
		{
			// The very end of the content: the last byte in the hex domain,
			// the place just past the content in the text one
			hex_cursor = hex_cursor_text ? size : max (size - 1, (std::int64_t) 0);
			hex_cursor_digit = 1;
		}
		else if (line_bytes_here > 0)
		{
			// The last character of the line: its start in the text domain
			hex_cursor = line_start + line_bytes_here - 1;
			hex_cursor_digit = 1;
		}
		else if (hex_cursor_text && line_start > 0)
		{
			// An empty line past the end of the content ends at its own
			// start, which is the zero padding position
			hex_cursor = line_start;
		}
	}
	else if (key == VK_INSERT)
	{
		// The insert key switches the text input between the insert and the
		// overwrite modes; the hex digits are always overwritten
		if (!hex_cursor_text)
		{
			return false;
		}

		auto overwrite = get_overwrite_mode ();

		*overwrite = !*overwrite;
	}
	else if (key == VK_BACK)
	{
		if (!hex_cursor_text)
		{
			return false;
		}

		if (!hex_backspace (file))
		{
			return false;
		}
	}
	else if (key == VK_DELETE)
	{
		if (!hex_cursor_text)
		{
			return false;
		}

		if (!hex_delete (file))
		{
			return false;
		}
	}
	else if (!hex_cursor_text)
	{
		// The hex domain takes the hex digits only; every other key is
		// consumed without changing anything
		auto digit = (modifiers & (ctrl | alt)) ? -1 : hex_digit_value (key);

		if (digit >= 0)
		{
			type_hex_digit (file, digit);
		}

		return true;
	}
	else
	{
		// The text domain takes the typed characters
		wchar_t chars[8] = {};
		auto converted = 0;

		if (!typed_chars (key, modifiers, chars, &converted))
		{
			// The keys producing no text are ignored in the text domain too
			return true;
		}

		type_hex_char (file, std::wstring { chars, (size_t) converted });
	}

	// The offsets are clamped to the content bounds during the next draw
	clamp_hex_cursor (file);

	return true;
}


std::int64_t FileEditor::hex_mouse_offset (bool text_domain, ::Wenv::Display::Rect area, int hex_top, ::Wenv::Display::Pos position)
{
	auto hx = hex_view.hex_column_x (area.x);
	auto tx = hex_view.text_column_x (area.x);

	// The byte of the line: the position is mapped by the column of the
	// selection domain, clamped into it when the drag has left the area
	// sideways
	auto byte = text_domain
		? max (0, min (position.x - tx, HexView::LINE_BYTES - 1))
		: HexView::hex_byte_at (max (0, min (position.x - hx, HexView::HEX_WIDTH - 1)));

	// The line of the position; a drag may leave the area above or below,
	// the offset is snapped into the file bounds by the resolution
	return (std::int64_t) (hex_top + position.y) * HexView::LINE_BYTES + byte;
}

bool FileEditor::handle_click (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers)
{
	// Only the plain left-button clicks react in the editor
	if (modifiers & (MOUSE_RIGHT_BUTTON | MOUSE_DOUBLE_CLICK))
	{
		return false;
	}

	if (current_context == nullptr)
	{
		return false;
	}

	auto full_path = get_full_path ();

	if (full_path.empty ())
	{
		return false;
	}

	// The hex view mouse makes the selections in its columns; in the editing
	// mode the press also places the byte cursor
	if (*get_file_hex_mode (full_path))
	{
		auto hex_top = get_file_hex_top_line (full_path);
		auto file = get_file ();
		auto code_page = file != nullptr ? file->get_code_page () : 65001;

		auto hx = hex_view.hex_column_x (client_area.x);
		auto tx = hex_view.text_column_x (client_area.x);

		// The column the press has landed in, if any
		bool text_domain = false;
		auto byte = 0;
		bool in_column = false;

		if (position.x >= hx && position.x < hx + HexView::HEX_WIDTH)
		{
			in_column = true;
			byte = HexView::hex_byte_at (position.x - hx);
		}
		else if (position.x >= tx && position.x < tx + HexView::LINE_BYTES)
		{
			in_column = true;
			text_domain = true;
			byte = max (0, min (position.x - tx, HexView::LINE_BYTES - 1));
		}

		// Any press drops the previous selection, whatever column it was
		// made in
		hex_view.clear_selection ();

		if (in_column)
		{
			auto offset = (std::int64_t) (*hex_top + position.y) * HexView::LINE_BYTES + byte;

			// The pressed byte (the character it belongs to in the text
			// domain) becomes the selection the following drag extends
			hex_view.begin_selection (text_domain, offset, code_page);

			// In the editing mode the press also places the hex cursor
			if (*get_is_editing ())
			{
				hex_cursor = offset;
				hex_cursor_text = text_domain;
				hex_cursor_digit = 0;
				clamp_hex_cursor (file);
			}
		}

		redraw_all (*get_focused_path ());

		return true;
	}

	// The click lands on the visible portion of the content: the row and
	// the column of the click within it. A click outside the content bounds
	// is fine: the cursor positions itself past the content the same way
	// the keyboard navigation does
	auto top = get_file_top_line (full_path);
	auto left = get_file_left_column (full_path);
	auto tab_width = *get_tab_width (current_display->get_persistent_context ());

	// The viewing mode has no cursor to move: the mouse press is answered
	// by the selection reaction only
	if (!*get_is_editing ())
	{
		auto handled = mouse_press_selection (modifiers, top, left, tab_width, position);

		if (handled)
		{
			redraw_all (*get_focused_path ());
		}

		return handled;
	}

	auto line = *top + position.y;
	auto column = *left + position.x;

	// The plain press makes its common selection changes; the shift one is
	// answered by the extension below. The cursor is moved as usual in the
	// either case
	mouse_press_selection (modifiers, top, left, tab_width, position);

	// The modifier flag of the shift key (see Window::current_mods)
	constexpr int shift = 2;

	auto cursor_line = get_file_cursor_line (full_path);
	auto cursor_pos = get_file_cursor_pos (full_path);

	// The place the cursor moves from: with the shift key down it becomes
	// the second end of the extended selection
	auto old_line = *cursor_line;
	auto old_pos = *cursor_pos;

	*cursor_line = line;
	*cursor_pos = file_line_raw_pos (get_file (), line, column, tab_width);

	if (modifiers & shift)
	{
		extend_selection (old_line, old_pos, *cursor_line, *cursor_pos);
	}

	// The redraw updates the cursor position of the display and marks the
	// characters modified, so the cursor is actually repainted at the new
	// place (it is drawn within the invalidated region only)
	redraw_all (*get_focused_path ());

	return true;
}

bool FileEditor::handle_keydown (unsigned int key, int modifiers)
{
	if (current_context == nullptr)
	{
		return false;
	}

	auto path = *get_focused_path ();
	auto area = get_client_area (path);

	// Reconstruct full path to look up per-file position in persistent context
	auto full_path = get_full_path ();

	if (full_path.empty ())
	{
		return false;
	}

	auto top = get_file_top_line (full_path);
	auto left = get_file_left_column (full_path);
	auto is_editing = get_is_editing ();

	// The modifier flag of the control key (see Window::current_mods)
	constexpr int ctrl = 1;

	// The modifier flag of the shift key (see Window::current_mods)
	constexpr int shift = 2;

	// The modifier flag of the alt key (see Window::current_mods)
	constexpr int alt = 4;

	// Ctrl+F and Alt+S toggle the search popup, the F7 func menu command
	// opens and closes it as well
	if
	(
		(key == 'F' && (modifiers & ctrl) && !(modifiers & alt)) ||
		(key == 'S' && (modifiers & alt) && !(modifiers & ctrl))
	)
	{
		toggle_editor_search (current_display, current_context);
		return true;
	}

	// The Escape key is owned by the editor: it closes the editor unless
	// it is editing a file with unsaved changes, which cannot be lost by
	// an accidental keypress
	if (key == VK_ESCAPE)
	{
		if (!*is_editing || !*get_pending_changes ())
		{
			editor_exit (current_display, current_context);
		}

		return true;
	}

	// The hex view copies its own selection: the contiguous hex digits of
	// the selected bytes, or the characters they decode to for the text
	// domain selection
	if ((modifiers & ctrl) && key == 'C' && copy_hex_selection ())
	{
		return true;
	}

	// The clipboard keys copy the selected text in both modes; the cut in
	// the editing mode also removes the selected fragment, the same way the
	// Delete key does
	if ((modifiers & ctrl) && (key == 'C' || key == 'X') && copy_selection ())
	{
		if (key == 'X' && *is_editing)
		{
			auto cursor_line = get_file_cursor_line (full_path);
			auto cursor_pos = get_file_cursor_pos (full_path);

			delete_selection (cursor_line, cursor_pos);
			update_pending_changes ();
		}

		// The redraw shows the selection consumed by the cut
		redraw_all (path);

		return true;
	}

	// The hex view mode: the editing one moves the byte cursor and edits the
	// raw content, the viewing one only scrolls the viewport the way the
	// text viewing mode does
	if (*get_file_hex_mode (full_path))
	{
		if (*is_editing)
		{
			auto file = get_file ();

			if (!handle_hex_edit_key (file, area, key, modifiers))
			{
				return false;
			}

			// The byte edits change the unsaved changes flag of the context
			update_pending_changes ();

			redraw_all (path);

			return true;
		}

		auto hex_top = get_file_hex_top_line (full_path);

		if (key == VK_UP)
		{
			(*hex_top)--;
		}
		else if (key == VK_DOWN)
		{
			(*hex_top)++;
		}
		else if (key == VK_PRIOR)
		{
			*hex_top -= area.height > 0 ? area.height : 1;
		}
		else if (key == VK_NEXT)
		{
			*hex_top += area.height > 0 ? area.height : 1;
		}
		else if (key == VK_HOME && (modifiers & ctrl))
		{
			*hex_top = 0;
		}
		else if (key == VK_END && (modifiers & ctrl))
		{
			// The past-the-end value is clamped to the content bounds
			// during the redraw
			hex_view.ensure (full_path);
			*hex_top = hex_view.line_count ();
		}
		else
		{
			return false;
		}

		// The offsets are clamped to the content bounds during redraw
		redraw_all (path);

		return true;
	}

	if (*is_editing)
	{
		// The editing mode: the keys move the cursor in the raw coordinates
		// of the file, the viewport follows its display position
		auto cursor_line = get_file_cursor_line (full_path);
		auto cursor_pos = get_file_cursor_pos (full_path);

		// The place the cursor moves from: with the shift key down it is
		// one of the ends of the extended selection
		auto old_line = *cursor_line;
		auto old_pos = *cursor_pos;

		// The keys that move the cursor: the shift-assisted ones extend the
		// selection
		bool moves_cursor = key == VK_UP || key == VK_DOWN || key == VK_LEFT || key == VK_RIGHT
			|| key == VK_PRIOR || key == VK_NEXT || key == VK_HOME || key == VK_END;

		// The movement keys always succeed; the text editing keys report
		// whether they actually changed anything
		bool handled = true;

		// The vertical movement keeps the display column of the cursor,
		// which may differ from its logical position on a line with tabs
		bool vertical = key == VK_UP || key == VK_DOWN || key == VK_PRIOR || key == VK_NEXT;
		auto tab_width = *get_tab_width (current_display->get_persistent_context ());
		auto keep_column = vertical
			? file_line_display_pos (get_file (), *cursor_line, *cursor_pos, tab_width)
			: -1;

		if (key == VK_UP)
		{
			(*cursor_line)--;
		}
		else if (key == VK_DOWN)
		{
			(*cursor_line)++;
		}
		else if (key == VK_LEFT)
		{
			// Ctrl+Left moves by words, plain Left moves by characters
			if (modifiers & ctrl)
			{
				move_word_left (cursor_line, cursor_pos);
			}
			else
			{
				auto file = get_file ();

				if (file != nullptr && *cursor_line >= 0 && *cursor_line < (int) file->lines.size ())
				{
					auto it = file->lines.begin ();
					std::advance (it, *cursor_line);
					*cursor_pos = utf8_prev_pos (it->raw_data, *cursor_pos);
				}
				else
				{
					(*cursor_pos)--;
				}
			}
		}
		else if (key == VK_RIGHT)
		{
			// Ctrl+Right moves by words, plain Right moves by characters
			if (modifiers & ctrl)
			{
				move_word_right (cursor_line, cursor_pos);
			}
			else
			{
				auto file = get_file ();

				if (file != nullptr && *cursor_line >= 0 && *cursor_line < (int) file->lines.size ())
				{
					auto it = file->lines.begin ();
					std::advance (it, *cursor_line);
					*cursor_pos = utf8_next_pos (it->raw_data, *cursor_pos);
				}
				else
				{
					(*cursor_pos)++;
				}
			}
		}
		else if (key == VK_PRIOR)
		{
			*cursor_line -= area.height > 0 ? area.height : 1;
		}
		else if (key == VK_NEXT)
		{
			*cursor_line += area.height > 0 ? area.height : 1;
		}
		else if (key == VK_HOME)
		{
			*cursor_pos = 0;

			if (modifiers & ctrl)
			{
				*cursor_line = 0;
			}
		}
		else if (key == VK_END)
		{
			if (modifiers & ctrl)
			{
				auto file = get_file ();
				auto line_count = file != nullptr ? file->get_line_count () : UNKNOWN_LINE_COUNT;

				// The last line of a not fully loaded file is unknown - the
				// key is ignored for such files
				if (line_count == UNKNOWN_LINE_COUNT)
				{
					return true;
				}

				*cursor_line = line_count - 1;
				*cursor_pos = file_line_length (get_file (), *cursor_line);
			}
			else
			{
				*cursor_pos = file_line_length (get_file (), *cursor_line);
			}
		}
		else if (key == VK_INSERT)
		{
			// The Insert key switches between inserting and overwriting text
			auto overwrite_mode = get_overwrite_mode ();

			*overwrite_mode = !*overwrite_mode;
		}
		else if (key == VK_BACK)
		{
			// Backspace removes the whole selection when there is one,
			// otherwise the character just before the cursor
			handled = delete_selection (cursor_line, cursor_pos)
				|| backspace_at_cursor (cursor_line, cursor_pos);
		}
		else if (key == VK_DELETE)
		{
			// Delete removes the whole selection when there is one,
			// otherwise the character at the cursor
			handled = delete_selection (cursor_line, cursor_pos)
				|| delete_at_cursor (cursor_line, cursor_pos);
		}
		else if (key == 'Z' && (modifiers & ctrl))
		{
			// Ctrl+Z applies and drops the last undo operation
			handled = undo_last (cursor_line, cursor_pos);
		}
		else if (key == 'V' && (modifiers & ctrl))
		{
			// Ctrl+V pastes the clipboard text: in place of the selection
			// when there is one, at the cursor place otherwise
			handled = paste_clipboard (cursor_line, cursor_pos);
		}
		else
		{
			// A regular keypress: it replaces the selection when there is
			// one, otherwise it is inserted at the cursor position
			handled = replace_selection (key, modifiers, cursor_line, cursor_pos)
				|| insert_typed_char (key, modifiers, cursor_line, cursor_pos);
		}

		// A no-op text editing key is reported as unhandled
		if (!handled)
		{
			return false;
		}

		// The editing keys may have changed the undo stack, which shows up
		// in the unsaved changes flag of the context
		update_pending_changes ();

		// The kept display column is converted back to the logical position
		// in the line the cursor has arrived to
		if (vertical)
		{
			*cursor_pos = file_line_raw_pos (get_file (), *cursor_line, keep_column, tab_width);
		}

		// The cursor cannot go beyond the first line and its first position
		*cursor_line = max (*cursor_line, 0);
		*cursor_pos = max (*cursor_pos, 0);

		// The shift-assisted cursor movement extends the selection; the
		// movement without the shift key leaves the selection alone
		if (moves_cursor && (modifiers & shift))
		{
			extend_selection (old_line, old_pos, *cursor_line, *cursor_pos);
		}
	}
	else
	{
		// The viewing mode: the keys scroll the viewport
		if (key == VK_UP)
		{
			(*top)--;
		}
		else if (key == VK_DOWN)
		{
			(*top)++;
		}
		else if (key == VK_LEFT)
		{
			(*left)--;
		}
		else if (key == VK_RIGHT)
		{
			(*left)++;
		}
		else if (key == VK_PRIOR)
		{
			*top -= area.height > 0 ? area.height : 1;
		}
		else if (key == VK_NEXT)
		{
			*top += area.height > 0 ? area.height : 1;
		}
		else
		{
			return false;
		}
	}

	// The offsets are clamped to the content bounds during redraw
	redraw_all (path);

	return true;
}

bool FileEditor::handle_keyup (unsigned int key, int modifiers)
{
	// The released shift key finishes the keyboard selection: the next
	// shift-assisted movement starts a new range instead of moving the ends
	// of this one
	if (key == VK_SHIFT && !selected_ranges.empty ())
	{
		finalize_selection ();

		// The finalized range may have been dropped
		return true;
	}

	// The released left mouse button finishes the drag selection started by
	// its press, the same way the released shift key finishes the keyboard
	// one
	if (key == VK_LBUTTON && mouse_selecting)
	{
		mouse_selecting = false;
		finalize_selection ();

		// The finalized range may have been dropped
		return true;
	}

	// The released left mouse button finishes the hex view drag selection
	// the same way; the selection itself stays in place
	if (key == VK_LBUTTON && hex_view.is_selecting ())
	{
		hex_view.end_mouse_drag ();

		return true;
	}

	return false;
}

void FileEditor::extend_selection (int old_line, int old_pos, int new_line, int new_pos)
{
	// The selection in progress keeps being made: the end the cursor sits
	// on follows the movement
	bool keeps_making = !selection_finalized && !selected_ranges.empty ();

	if (keeps_making)
	{
		auto &first = selected_ranges.front ();

		if (old_line == first.start_line && old_pos == first.start_pos)
		{
			// The cursor sits on the beginning of the range
			first.start_line = new_line;
			first.start_pos = new_pos;
		}
		else if (old_line == first.end_line && old_pos == first.end_pos)
		{
			// The cursor sits just past the end of the range
			first.end_line = new_line;
			first.end_pos = new_pos;
		}
		else
		{
			// The cursor has lost the range, which cannot normally happen
			// while the selection is in progress: a new one is started
			keeps_making = false;
		}
	}

	if (!keeps_making)
	{
		// The previous selection is replaced: the new range spans the
		// characters the movement has passed over
		if (!selected_ranges.empty ())
		{
			selected_ranges.erase (selected_ranges.begin ());
		}

		selection_finalized = false;

		selected_ranges.insert (selected_ranges.begin (), pos_less (new_line, new_pos, old_line, old_pos)
			? SelectedRange { new_line, new_pos, old_line, old_pos }
			: SelectedRange { old_line, old_pos, new_line, new_pos });
	}
}

void FileEditor::finalize_selection ()
{
	selection_finalized = true;

	// An empty range selects nothing: it is dropped from the list
	if (!selected_ranges.empty ())
	{
		auto &first = selected_ranges.front ();

		if (pos_less (first.end_line, first.end_pos, first.start_line, first.start_pos))
		{
			selected_ranges.erase (selected_ranges.begin ());
		}
	}
}

void FileEditor::begin_mouse_drag (int *top, int *left, int tab_width, ::Wenv::Display::Pos position)
{
	auto line = *top + position.y;
	auto column = *left + position.x;

	mouse_selecting = true;
	drag_anchor_line = line;
	drag_anchor_pos = file_line_raw_pos (get_file (), line, column, tab_width);
}

bool FileEditor::mouse_press_selection (int modifiers, int *top, int *left, int tab_width, ::Wenv::Display::Pos position)
{
	// The modifier flag of the shift key (see Window::current_mods)
	constexpr int shift = 2;

	// The shift-assisted press is not answered here: in the editing mode it
	// extends the selection the usual way, in the viewing mode there is no
	// cursor to extend from
	if (modifiers & shift)
	{
		return false;
	}

	if (!selected_ranges.empty () && selection_finalized)
	{
		// The click clears the finished selection; the drag that may follow
		// it creates a new one starting from the pressed character
		clear_selection ();
		begin_mouse_drag (top, left, tab_width, position);

		return true;
	}

	if (selected_ranges.empty ())
	{
		// The press starts the drag selection with the single character
		// under the mouse
		begin_mouse_drag (top, left, tab_width, position);
		selected_ranges.push_back ({ drag_anchor_line, drag_anchor_pos, drag_anchor_line, drag_anchor_pos + 1 });

		return true;
	}

	// The keyboard selection still in progress is left alone
	return false;
}

bool FileEditor::handle_mouse_drag (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers)
{
	// Only the drag started by the own press of the left button is answered
	if ((!mouse_selecting && !hex_view.is_selecting ()) || current_context == nullptr)
	{
		return false;
	}

	auto full_path = get_full_path ();

	if (full_path.empty ())
	{
		return false;
	}

	// The hex drag extends the selection made in one of the hex view
	// columns
	if (hex_view.is_selecting ())
	{
		auto hex_top = get_file_hex_top_line (full_path);
		auto file = get_file ();
		auto code_page = file != nullptr ? file->get_code_page () : 65001;

		// The mouse end of the selection follows the position; the drag
		// that has left the domain column selects its edge bytes
		hex_view.drag_selection (hex_mouse_offset (hex_view.is_text_domain (), client_area, *hex_top, position), code_page);

		// The redraw shows the moved end of the selection band
		redraw_all (*get_focused_path ());

		return true;
	}

	auto top = get_file_top_line (full_path);
	auto left = get_file_left_column (full_path);
	auto tab_width = *get_tab_width (current_display->get_persistent_context ());

	auto line = *top + position.y;
	auto column = *left + position.x;
	auto pos = file_line_raw_pos (get_file (), line, column, tab_width);

	// The selection spans the characters from the anchor one to the one
	// under the mouse; when the mouse has moved before the anchor, the far
	// end of the range becomes its beginning
	SelectedRange range = pos_less (line, pos, drag_anchor_line, drag_anchor_pos)
		? SelectedRange { line, pos, drag_anchor_line, drag_anchor_pos + 1 }
		: SelectedRange { drag_anchor_line, drag_anchor_pos, line, pos + 1 };

	// The first movement of the drag that has started by clearing the
	// finished selection creates the range, the following ones move its
	// mouse end
	if (selected_ranges.empty ())
	{
		selected_ranges.push_back (range);
	}
	else
	{
		selected_ranges[0] = range;
	}

	// In the editing mode the cursor follows the mouse as well
	if (*get_is_editing ())
	{
		auto cursor_line = get_file_cursor_line (full_path);
		auto cursor_pos = get_file_cursor_pos (full_path);

		*cursor_line = line;
		*cursor_pos = pos;
	}

	// The redraw shows the moved end of the selection band
	redraw_all (*get_focused_path ());

	return true;
}

bool FileEditor::handle_mouse_wheel (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int direction, int modifiers)
{
	(void) position;

	// The modifier flag of the control key (see Window::current_mods)
	constexpr int ctrl = 1;

	auto full_path = get_full_path ();
	auto file = get_file ();

	if (full_path.empty () || file == nullptr)
	{
		return false;
	}

	// The hex view rolls its viewport the way the text viewing mode does;
	// there is no cursor to ride along
	if (*get_file_hex_mode (full_path))
	{
		// There is no horizontal scrolling in the hex view
		if (modifiers & ctrl)
		{
			return false;
		}

		auto hex_top = get_file_hex_top_line (full_path);

		*hex_top += direction;

		// The scroll cannot go past the content: the same clamping the
		// redraw applies before drawing
		hex_view.ensure (full_path);
		auto visible_height = client_area.height > 0 ? client_area.height : 1;

		*hex_top = max (*hex_top, 0);
		*hex_top = min (*hex_top, max (0, hex_view.line_count () - visible_height));

		redraw_all (*get_focused_path ());

		return true;
	}

	// Store position in persistent context per file, keyed by full path
	auto top = get_file_top_line (full_path);
	auto left = get_file_left_column (full_path);

	// The wheel rolls the viewport the way the arrow keys do: the plain
	// wheel rolls it vertically, the Ctrl-assisted one horizontally
	if (modifiers & ctrl)
	{
		*left += direction;
	}
	else
	{
		*top += direction;
	}

	// At least one line and one column are always visible
	auto visible_height = client_area.height > 0 ? client_area.height : 1;
	auto visible_width = client_area.width > 0 ? client_area.width : 1;

	// The scroll cannot go past the content: the same clamping the redraw
	// applies before drawing
	clamp_viewport (file, top, left, visible_width, visible_height);

	// The viewing mode has no cursor: the viewport is all there is
	if (!*get_is_editing ())
	{
		redraw_all (*get_focused_path ());

		return true;
	}

	// The editing mode keeps the input cursor on the screen: it rides with
	// its text while the scroll lets it stay in the visible window, and
	// holds the edge of the window the scroll has pushed it to
	auto cursor_line = get_file_cursor_line (full_path);
	auto cursor_pos = get_file_cursor_pos (full_path);
	auto tab_width = *get_tab_width (current_display->get_persistent_context ());

	if (modifiers & ctrl)
	{
		// The horizontal scroll pushes the cursor out of the window by its
		// display column: the cursor holds the edge column of the window
		auto display_pos = file_line_display_pos (file, *cursor_line, *cursor_pos, tab_width);

		if (display_pos < *left)
		{
			*cursor_pos = file_line_raw_pos (file, *cursor_line, *left, tab_width);
		}
		else if (display_pos >= *left + visible_width)
		{
			*cursor_pos = file_line_raw_pos (file, *cursor_line, *left + visible_width - 1, tab_width);
		}
	}
	else
	{
		// The vertical scroll pushes the cursor out of the window by its
		// line: the cursor moves onto the line at the edge of the window
		// (past the end of the file when there is no such line) keeping
		// its display column
		if (*cursor_line < *top || *cursor_line >= *top + visible_height)
		{
			auto keep_column = file_line_display_pos (file, *cursor_line, *cursor_pos, tab_width);

			*cursor_line = min (max (*cursor_line, *top), *top + visible_height - 1);
			*cursor_pos = file_line_raw_pos (file, *cursor_line, keep_column, tab_width);
		}
	}

	// The redraw shows the rolled viewport and the adjusted cursor
	redraw_all (*get_focused_path ());

	return true;
}

// The iterator to the given line of the file; the line must exist
static std::list<FileLine>::iterator line_iterator (File *file, int line)
{
	auto it = file->lines.begin ();
	std::advance (it, line);
	return it;
}

// A character of a raw line: its byte offset and whether it is a word
// character (a unicode letter or a digit)
struct LineChar
{
	int pos;
	bool word;
};

// True when the utf-8 character in the given byte range is a word character:
// a unicode letter or a digit. The Windows character type table is used, so
// the letters outside the ASCII range are recognized as well.
static bool is_word_char (const std::string &raw, int pos, int length)
{
	auto text = maxy::strings::utf8towchar (raw.substr (pos, length));

	if (text.empty ())
	{
		return false;
	}

	std::vector<WORD> types (text.size (), 0);

	if (!GetStringTypeW (CT_CTYPE1, text.data (), (int) text.size (), types.data ()))
	{
		return false;
	}

	for (auto type : types)
	{
		if (type & (C1_ALPHA | C1_DIGIT))
		{
			return true;
		}
	}

	return false;
}

// Split the raw line into its characters, marking the word characters
static std::vector<LineChar> line_chars (const std::string &raw)
{
	std::vector<LineChar> chars;

	for (int pos = 0; pos < (int) raw.size (); )
	{
		auto length = utf8_char_length (raw[pos]);

		chars.push_back ({ pos, is_word_char (raw, pos, length) });
		pos += length;
	}

	return chars;
}

// The index of the character starting at or before the given raw position;
// -1 when the position is before the first character
static int char_index_at (const std::vector<LineChar> &chars, int pos)
{
	auto index = -1;

	for (int i = 0; i < (int) chars.size () && chars[i].pos <= pos; i++)
	{
		index = i;
	}

	return index;
}

// The index of the first character of the word that contains the given
// character index, which must be a word character
static int word_start_index (const std::vector<LineChar> &chars, int index)
{
	while (index > 0 && chars[index - 1].word)
	{
		index--;
	}

	return index;
}

void FileEditor::move_word_left (int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	if (file == nullptr || file->lines.empty ())
	{
		return;
	}

	// The cursor is kept within the loaded content
	*cursor_line = max (0, min (*cursor_line, (int) file->lines.size () - 1));

	auto it = line_iterator (file, *cursor_line);
	auto chars = line_chars (it->raw_data);

	// The character just before the cursor: a cursor past the end of the
	// line starts at its last character
	auto index = char_index_at (chars, *cursor_pos - 1);

	while (true)
	{
		// The nearest word character to the left
		while (index >= 0 && !chars[index].word)
		{
			index--;
		}

		if (index >= 0)
		{
			// The cursor goes to the first character of the found word
			*cursor_pos = chars[word_start_index (chars, index)].pos;
			return;
		}

		// No word on this line: the search continues at the end of the
		// previous line, stopping at the beginning of the file
		if (*cursor_line == 0)
		{
			*cursor_pos = 0;
			return;
		}

		(*cursor_line)--;
		it = std::prev (it);
		chars = line_chars (it->raw_data);
		index = (int) chars.size () - 1;
	}
}

void FileEditor::move_word_right (int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	if (file == nullptr || file->lines.empty ())
	{
		return;
	}

	// The cursor is kept within the loaded content
	*cursor_line = max (0, min (*cursor_line, (int) file->lines.size () - 1));

	auto it = line_iterator (file, *cursor_line);
	auto pos = max (*cursor_pos, 0);

	// The first line is searched from the cursor, the following ones from
	// their beginning
	bool from_cursor = true;

	while (true)
	{
		auto chars = line_chars (it->raw_data);
		auto raw_len = (int) it->raw_data.size ();

		// The index the search starts at. The current word is skipped when
		// the cursor is on one of its characters, so the next word is the
		// one after it; a cursor past the line end has nothing to search.
		auto start = 0;

		if (from_cursor)
		{
			auto under = char_index_at (chars, pos);

			if (pos >= raw_len)
			{
				start = (int) chars.size ();
			}
			else if (under >= 0 && chars[under].word)
			{
				start = under + 1;
			}
			else
			{
				start = max (under, 0);
			}
		}

		// The first character of the nearest word to the right
		for (int i = start; i < (int) chars.size (); i++)
		{
			if (chars[i].word && (i == 0 || !chars[i - 1].word))
			{
				*cursor_pos = chars[i].pos;
				return;
			}
		}

		// No word on this line: the search continues at the beginning of
		// the next line, stopping at the end of the file
		if (*cursor_line >= (int) file->lines.size () - 1)
		{
			*cursor_pos = raw_len;
			return;
		}

		(*cursor_line)++;
		it = std::next (it);
		from_cursor = false;
	}
}

void FileEditor::record_undo (UndoOperation op)
{
	// An edit made while the stack is below the saved state makes that
	// state unreachable by undoing: the marker goes to -1, so the file
	// stays edited until it is saved again
	if ((int) undo_stack.size () < saved_undo_stack_size)
	{
		saved_undo_stack_size = -1;
	}

	undo_stack.push_back (op);
}

void FileEditor::chain_undo (int first)
{
	// Every operation after the first one belongs to the same multi-range
	// edit: undoing it continues with the operation before it
	for (auto i = first + 1; i < (int) undo_stack.size (); i++)
	{
		undo_stack[i].chain = true;
	}
}

// True when the byte is a utf-8 continuation byte (10xxxxxx)
static bool is_utf8_continuation (char byte)
{
	return ((unsigned char) byte & 0xC0) == 0x80;
}

// The unicode characters produced by the typed key (at most eight of them);
// false for the keys producing no text: the shortcuts with ctrl or alt held
// and the dead keys
static bool typed_chars (unsigned int key, int modifiers, wchar_t *chars, int *converted)
{
	// Keys with ctrl or alt held are shortcuts, not text input
	constexpr int ctrl = 1;
	constexpr int alt = 4;

	if (modifiers & ctrl || modifiers & alt)
	{
		return false;
	}

	// The key to character conversion uses the shift state of the modifiers
	BYTE keys[256] = {};
	if (modifiers & 2)
	{
		keys[VK_SHIFT] = 0x80;
	}

	// Zero characters for keys that produce no text, negative for dead keys
	*converted = (int) ToUnicode (key, 0, keys, chars, 8, 0);

	return *converted > 0;
}

bool FileEditor::insert_typed_char (unsigned int key, int modifiers, int *cursor_line, int *cursor_pos)
{
	// The typed characters of the key
	wchar_t chars[8] = {};
	auto converted = 0;

	auto file = get_file ();

	if (file == nullptr || !typed_chars (key, modifiers, chars, &converted))
	{
		return false;
	}

	// The typed characters replace the characters under the cursor only in
	// the overwrite mode, only when the cursor is on an existing line before
	// its end (past the end the input appends, as in the insert mode) and
	// only for plain characters (a newline is inserted rather than replaces)
	auto overwrite = get_overwrite_mode ();
	bool replaces = overwrite != nullptr && *overwrite
		&& *cursor_line >= 0 && *cursor_line < (int) file->lines.size ()
		&& *cursor_pos >= 0 && *cursor_pos < file_line_length (file, *cursor_line);

	for (int i = 0; replaces && i < converted; i++)
	{
		if (chars[i] == L'\r' || chars[i] == L'\n')
		{
			replaces = false;
		}
	}

	if (replaces)
	{
		auto replace_line = *cursor_line;
		auto replace_pos = *cursor_pos;
		auto it = line_iterator (file, replace_line);

		// All the characters typed by this keypress form one replacement:
		// each character takes the place of the character under the cursor,
		// and the extra ones (typed past the line end) are just appended
		std::string inserted;
		std::string removed;

		for (int i = 0; i < converted; i++)
		{
			auto utf8 = maxy::strings::wchartoutf8 (std::wstring { chars[i] });
			auto pos = (size_t) *cursor_pos;

			if (pos < it->raw_data.size ())
			{
				auto length = utf8_char_length (it->raw_data[pos]);

				removed += it->raw_data.substr (pos, length);
				it->raw_data.erase (pos, length);
			}

			it->raw_data.insert (pos, utf8);
			inserted += utf8;
			*cursor_pos = (int) pos + (int) utf8.size ();
		}

		// The edited line may have become the longest one
		file->measure (*it);

		// The replaced characters may have changed how the line is colored
		file->recolorize_from (replace_line);

		// The undo puts the replaced characters back in place of the inserted
		// ones
		record_undo
		({
			.type = UndoType::replace,
			.line = replace_line,
			.pos = replace_pos,
			.text = inserted,
			.removed = removed
		});

		return true;
	}

	// The beginning of the inserted text in the unmodified file: the old end
	// of the line when the line is padded, the old end of the file when the
	// lines are appended
	auto old_size = (int) file->lines.size ();
	auto start_line = 0;
	auto start_pos = 0;

	if (old_size > 0)
	{
		start_line = min (*cursor_line, old_size - 1);
		start_pos = *cursor_line < old_size
			? min (*cursor_pos, file_line_length (file, *cursor_line))
			: file_line_length (file, old_size - 1);
	}

	// The first line the insertion touches: the cursor line, or the first of
	// the empty lines appended when the cursor is past the end of file
	auto recolor_line = min (*cursor_line, old_size);

	// The cursor past the end of file: empty lines are appended so that the
	// cursor line exists and is the last of them
	if (*cursor_line >= (int) file->lines.size ())
	{
		// The line before the appended ones gets the separator; the cursor
		// line is the new last line and has no newline yet
		if (!file->lines.empty ())
		{
			file->lines.back ().newline = file->newline;
		}

		while (*cursor_line >= (int) file->lines.size ())
		{
			file->lines.push_back ({ {}, file->newline });
		}

		file->lines.back ().newline.clear ();
	}

	auto it = line_iterator (file, *cursor_line);

	// The cursor past the end of the line: the line is padded with spaces up
	// to the position just before the cursor so that the inserted character
	// becomes the last character of the line
	if (*cursor_pos > (int) it->raw_data.size ())
	{
		it->raw_data.append (*cursor_pos - (int) it->raw_data.size (), ' ');
	}

	for (int i = 0; i < converted; i++)
	{
		auto ch = chars[i];

		if (ch == L'\r' || ch == L'\n')
		{
			// The enter key produces a newline: the line is split at the
			// cursor, the part after the cursor becomes the new line. The
			// original newline of the line stays with the new line, the
			// inserted separator is the actual newline of the file
			auto split = (size_t) min (*cursor_pos, (int) it->raw_data.size ());
			auto tail = it->raw_data.substr (split);
			auto tail_newline = it->newline;

			it->raw_data.resize (split);
			it->newline = file->newline;

			it = file->lines.insert (std::next (it), FileLine { tail, tail_newline });

			(*cursor_line)++;
			*cursor_pos = 0;
		}
		else
		{
			// The character is inserted as utf-8 just before the character
			// that was under the cursor
			auto utf8 = maxy::strings::wchartoutf8 (std::wstring { ch });
			auto pos = (size_t) min (*cursor_pos, (int) it->raw_data.size ());

			it->raw_data.insert (pos, utf8);
			*cursor_pos += (int) utf8.size ();
		}

		// The edited line may have become the longest one
		file->measure (*it);
	}

	// The undo operation removes everything the input has added: the line
	// padding, the appended empty lines and the characters themselves
	record_undo
	({
		.type = UndoType::remove,
		.start_line = start_line,
		.start_pos = start_pos,
		.end_line = *cursor_line,
		.end_pos = *cursor_pos
	});

	// The split lines and the typed text may have changed the coloring; the
	// line after the last typed one is the first one the edit did not touch
	file->recolorize_from (recolor_line, *cursor_line + 1);

	return true;
}

bool FileEditor::backspace_at_cursor (int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	// Nothing to remove before the beginning of the file or beyond the
	// loaded content
	if (file == nullptr || file->lines.empty () || *cursor_line >= (int) file->lines.size ())
	{
		return false;
	}

	auto it = line_iterator (file, *cursor_line);
	auto pos = min (*cursor_pos, (int) it->raw_data.size ());

	// The cursor at the beginning of the line: the preceding newline is
	// removed, concatenating the line to the previous one
	if (pos == 0)
	{
		// The first line has no preceding newline
		if (*cursor_line == 0)
		{
			return false;
		}

		auto prev = std::prev (it);
		auto prev_length = (int) prev->raw_data.size ();

		// The newline of the merged line is the one of the joined line; the
		// removed separator of the previous line is restored by the undo
		prev->raw_data += it->raw_data;
		prev->newline = it->newline;
		file->lines.erase (it);

		// The merged line may have become the longest one
		file->measure (*prev);

		(*cursor_line)--;
		*cursor_pos = prev_length;

		// The undo operation inserts the removed newline back
		record_undo
		({
			.type = UndoType::insert,
			.line = *cursor_line,
			.pos = prev_length,
			.text = "\n"
		});

		// The merged line and the line after it may be colored differently
		file->recolorize_from (*cursor_line, *cursor_line + 1);

		return true;
	}

	// The character just before the cursor starts at the first byte that is
	// not a utf-8 continuation byte when scanning back from the cursor (at
	// most three of them may belong to one character)
	auto start = pos - 1;
	while (start > 0 && pos - start < 4 && is_utf8_continuation (it->raw_data[start]))
	{
		start--;
	}

	auto removed = it->raw_data.substr (start, pos - start);
	it->raw_data.erase (start, pos - start);
	*cursor_pos = start;

	// The undo operation inserts the removed character back
	record_undo
	({
		.type = UndoType::insert,
		.line = *cursor_line,
		.pos = start,
		.text = removed
	});

	// The rest of the line may have changed how it is colored
	file->recolorize_from (*cursor_line);

	return true;
}

bool FileEditor::delete_at_cursor (int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	// Nothing to remove beyond the loaded content
	if (file == nullptr || file->lines.empty () || *cursor_line >= (int) file->lines.size ())
	{
		return false;
	}

	auto it = line_iterator (file, *cursor_line);
	auto pos = min (*cursor_pos, (int) it->raw_data.size ());

	// The character at the cursor: its utf-8 byte sequence is removed
	if (pos < (int) it->raw_data.size ())
	{
		auto length = utf8_char_length (it->raw_data[pos]);
		auto removed = it->raw_data.substr (pos, length);

		it->raw_data.erase (pos, length);
		*cursor_pos = pos;

		// The undo operation inserts the removed character back
		record_undo
		({
			.type = UndoType::insert,
			.line = *cursor_line,
			.pos = pos,
			.text = removed
		});

		// The rest of the line may have changed how it is colored
		file->recolorize_from (*cursor_line);

		return true;
	}

	// The cursor is at or past the end of the line: the newline of the line
	// is removed, concatenating the next line to this one
	if (*cursor_line < (int) file->lines.size () - 1)
	{
		auto next = std::next (it);

		// The newline of the merged line is the one of the joined line
		it->raw_data += next->raw_data;
		it->newline = next->newline;
		file->lines.erase (next);

		// The merged line may have become the longest one
		file->measure (*it);

		// The cursor stays at the junction of the concatenated lines
		*cursor_pos = pos;

		// The undo operation inserts the removed newline back
		record_undo
		({
			.type = UndoType::insert,
			.line = *cursor_line,
			.pos = pos,
			.text = "\n"
		});

		// The merged line and the line after it may be colored differently
		file->recolorize_from (*cursor_line, *cursor_line + 1);

		return true;
	}

	// The cursor is at the end of the last line of a fully loaded file: the
	// trailing newline of the file is represented by the trailing empty line,
	// removing it concatenates the file without the newline
	if (file->is_fully_loaded () && file->lines.size () >= 2 && it->raw_data.empty ())
	{
		auto prev = std::prev (it);
		auto prev_length = (int) prev->raw_data.size ();

		// The trailing newline of the file is the newline of the line
		// before the trailing empty line
		prev->newline.clear ();
		file->lines.erase (it);

		*cursor_line = (int) file->lines.size () - 1;
		*cursor_pos = prev_length;

		// The undo operation inserts the removed newline back
		record_undo
		({
			.type = UndoType::insert,
			.line = *cursor_line,
			.pos = prev_length,
			.text = "\n"
		});

		return true;
	}

	return false;
}

// The utf-8 text to the windows clipboard as CF_UNICODETEXT: the content is
// widened and its \n separators are replaced with the \r\n the clipboard
// format uses
static bool copy_to_clipboard (HWND window, const std::string &utf8)
{
	// The clipboard text: the widened content with the CRLF separators
	std::wstring text;

	for (auto ch : maxy::strings::utf8towchar (utf8))
	{
		if (ch == L'\n')
		{
			text += L'\r';
		}

		text += ch;
	}

	// The clipboard serves a single opener at a time: the failure leaves
	// the previous content in place
	if (!OpenClipboard (window))
	{
		return false;
	}

	auto copied = false;
	auto handle = GlobalAlloc (GMEM_MOVEABLE, (text.size () + 1) * sizeof (wchar_t));

	if (handle != nullptr)
	{
		auto data = (wchar_t *) GlobalLock (handle);

		if (data != nullptr)
		{
			memcpy (data, text.c_str (), (text.size () + 1) * sizeof (wchar_t));
			GlobalUnlock (handle);

			// On success the system owns the allocation, on failure it is
			// freed here
			copied = SetClipboardData (CF_UNICODETEXT, handle) != nullptr;
		}

		if (!copied)
		{
			GlobalFree (handle);
		}
	}

	CloseClipboard ();

	return copied;
}

// The text of the windows clipboard as utf-8; empty when there is no text
// on it
static std::string clipboard_text ()
{
	std::string text;

	// The clipboard serves a single opener at a time
	if (!OpenClipboard (nullptr))
	{
		return text;
	}

	// The data handle is owned by the clipboard, it is only read here
	auto handle = GetClipboardData (CF_UNICODETEXT);

	if (handle != nullptr)
	{
		auto data = (wchar_t *) GlobalLock (handle);

		if (data != nullptr)
		{
			text = maxy::strings::wchartoutf8 (std::wstring { data });
			GlobalUnlock (handle);
		}
	}

	CloseClipboard ();

	return text;
}

// The hex view selection to the windows clipboard: the contiguous hex digits
// of the selected bytes, or the characters they decode to for the text
// domain selection; false when there is nothing selected to copy
bool FileEditor::copy_hex_selection ()
{
	auto file = get_file ();

	if (file == nullptr || !hex_view.has_selection ())
	{
		return false;
	}

	// The utf-8 text (or the hex digits) of the selection
	auto text = hex_view.selection_text (file->get_code_page ());

	if (text.empty ())
	{
		return false;
	}

	// The clipboard needs the owner window: opened without one, the system
	// would drop the data on the emptying of the clipboard
	if (current_display == nullptr || current_display->window == nullptr)
	{
		return false;
	}

	return copy_to_clipboard (current_display->window->hwnd, text);
}

// The selected ranges oriented from their earlier end and ordered by their
// place in the file, so the direction the selections were made in and the
// order they are listed in do not affect the result
static std::vector<SelectedRange> ordered_ranges (const std::vector<SelectedRange> &ranges)
{
	std::vector<SelectedRange> ordered = ranges;

	for (auto &range : ordered)
	{
		if (pos_less (range.end_line, range.end_pos, range.start_line, range.start_pos))
		{
			std::swap (range.start_line, range.end_line);
			std::swap (range.start_pos, range.end_pos);
		}
	}

	std::sort (ordered.begin (), ordered.end (), [] (const SelectedRange &a, const SelectedRange &b)
	{
		return pos_less (a.start_line, a.start_pos, b.start_line, b.start_pos);
	});

	return ordered;
}

bool FileEditor::normalize_range (SelectedRange range, int *start_line, int *start_pos, int *end_line, int *end_pos)
{
	auto file = get_file ();

	// Nothing to work with beyond the loaded content
	if (file == nullptr || file->lines.empty ())
	{
		return false;
	}

	// The range oriented from the earlier end to the later one
	if (pos_less (range.end_line, range.end_pos, range.start_line, range.start_pos))
	{
		std::swap (range.start_line, range.end_line);
		std::swap (range.start_pos, range.end_pos);
	}

	// An empty range selects nothing
	if (range.start_line == range.end_line && range.start_pos == range.end_pos)
	{
		return false;
	}

	// The range is clamped to the loaded content
	auto size = (int) file->lines.size ();
	*start_line = max (0, min (range.start_line, size - 1));
	*end_line = max (*start_line, min (range.end_line, size - 1));
	*start_pos = max (0, min (range.start_pos, (int) line_iterator (file, *start_line)->raw_data.size ()));
	*end_pos = max (0, min (range.end_pos, (int) line_iterator (file, *end_line)->raw_data.size ()));

	// The clamping may have emptied the range
	if (*start_line == *end_line && *start_pos >= *end_pos)
	{
		return false;
	}

	return true;
}

std::string FileEditor::range_text (int start_line, int start_pos, int end_line, int end_pos)
{
	auto file = get_file ();
	auto it = line_iterator (file, start_line);

	// The tail of the first line, the whole lines between the range ends
	// and the head of the last one, joined with the newline characters
	std::string text;

	if (start_line == end_line)
	{
		text = it->raw_data.substr (start_pos, end_pos - start_pos);
	}
	else
	{
		auto end_it = line_iterator (file, end_line);

		text = it->raw_data.substr (start_pos);

		for (auto middle = std::next (it); middle != end_it; ++middle)
		{
			text += "\n" + middle->raw_data;
		}

		text += "\n" + end_it->raw_data.substr (0, end_pos);
	}

	return text;
}

std::string FileEditor::selection_text ()
{
	auto file = get_file ();

	if (file == nullptr || file->lines.empty ())
	{
		return {};
	}

	auto ranges = ordered_ranges (selected_ranges);
	std::string text;

	// The end of the range copied last: the separator to the next range
	// depends on where it ends
	int previous_line = 0;
	int previous_pos = 0;
	bool has_previous = false;

	for (const auto &range : ranges)
	{
		int start_line, start_pos, end_line, end_pos;

		if (!normalize_range (range, &start_line, &start_pos, &end_line, &end_pos))
		{
			continue;
		}

		if (has_previous)
		{
			if (start_line != previous_line)
			{
				// The ranges of different lines are separated by a newline
				text += '\n';
			}
			else if (start_pos > previous_pos)
			{
				// The ranges of the same line are separated by a space only
				// when there are characters between them; the adjacent ones
				// are joined directly
				text += ' ';
			}
		}

		text += range_text (start_line, start_pos, end_line, end_pos);

		previous_line = end_line;
		previous_pos = end_pos;
		has_previous = true;
	}

	return text;
}

bool FileEditor::copy_selection ()
{
	// The selected text in the internal utf-8 form
	auto text = selection_text ();

	// Nothing selected: nothing to copy
	if (text.empty ())
	{
		return false;
	}

	// The clipboard needs the owner window: opened without one, the system
	// would drop the data on the emptying of the clipboard
	if (current_display == nullptr || current_display->window == nullptr)
	{
		return false;
	}

	return copy_to_clipboard (current_display->window->hwnd, text);
}

bool FileEditor::insert_text (const std::string &utf8, int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	// The empty text changes nothing
	if (file == nullptr || utf8.empty ())
	{
		return false;
	}

	// The \r characters of the clipboard text (the halves of its CRLF
	// pairs) do not belong to the file lines
	auto pasted = utf8;

	for (auto pos = pasted.find ('\r'); pos != std::string::npos; pos = pasted.find ('\r', pos))
	{
		pasted.erase (pos, 1);
	}

	// The beginning of the inserted text in the unmodified file: the old
	// end of the line when the line is padded, the old end of the file
	// when the lines are appended
	auto old_size = (int) file->lines.size ();
	auto start_line = 0;
	auto start_pos = 0;

	if (old_size > 0)
	{
		start_line = min (*cursor_line, old_size - 1);
		start_pos = *cursor_line < old_size
			? min (*cursor_pos, file_line_length (file, *cursor_line))
			: file_line_length (file, old_size - 1);
	}

	// The first line the insertion touches: the cursor line, or the first of
	// the empty lines appended when the cursor is past the end of file
	auto recolor_line = min (*cursor_line, old_size);

	// The cursor past the end of file: empty lines are appended so that
	// the cursor line exists and is the last of them
	if (*cursor_line >= (int) file->lines.size ())
	{
		// The line before the appended ones gets the separator; the cursor
		// line is the new last line and has no newline yet
		if (!file->lines.empty ())
		{
			file->lines.back ().newline = file->newline;
		}

		while (*cursor_line >= (int) file->lines.size ())
		{
			file->lines.push_back ({ {}, file->newline });
		}

		file->lines.back ().newline.clear ();
	}

	auto it = line_iterator (file, *cursor_line);

	// The cursor past the end of the line: the line is padded with spaces
	// up to the cursor so that the text begins at the old end of the line
	if (*cursor_pos > (int) it->raw_data.size ())
	{
		it->raw_data.append (*cursor_pos - (int) it->raw_data.size (), ' ');
	}

	// The tail of the line goes after the inserted text, keeping the
	// original newline of the line
	auto split = (size_t) min (*cursor_pos, (int) it->raw_data.size ());
	auto tail = it->raw_data.substr (split);
	auto tail_newline = it->newline;
	it->raw_data.resize (split);

	auto line_index = *cursor_line;

	// The text is inserted chunk by chunk, the newlines in it split the
	// line; the separators created by the insertion are the actual newline
	// of the file, the last chunk line keeps the newline of the tail
	for (size_t chunk_start = 0; ; )
	{
		auto nl = pasted.find ('\n', chunk_start);
		auto chunk_end = nl == std::string::npos ? pasted.size () : nl;

		it->raw_data += pasted.substr (chunk_start, chunk_end - chunk_start);
		it->newline = nl == std::string::npos ? tail_newline : file->newline;

		// The edited line may have become the longest one
		file->measure (*it);

		// The cursor stands just past the inserted text
		*cursor_line = line_index;
		*cursor_pos = (int) it->raw_data.size ();

		if (nl == std::string::npos)
		{
			break;
		}

		// The empty line for the next chunk (the explicit FileLine value,
		// since a bare {} would bind to the initializer_list overload of
		// insert and insert nothing)
		it = file->lines.insert (std::next (it), FileLine {});
		line_index++;
		chunk_start = nl + 1;
	}

	// The tail goes after the inserted text
	it->raw_data += tail;
	file->measure (*it);

	// The undo operation removes everything the input has added: the line
	// padding, the appended empty lines and the text itself
	record_undo
	({
		.type = UndoType::remove,
		.start_line = start_line,
		.start_pos = start_pos,
		.end_line = *cursor_line,
		.end_pos = *cursor_pos
	});

	// The inserted text and the split lines may have changed the coloring;
	// the line after the last pasted one is the first one the edit did not touch
	file->recolorize_from (recolor_line, *cursor_line + 1);

	return true;
}

bool FileEditor::paste_clipboard (int *cursor_line, int *cursor_pos)
{
	// The text of the clipboard
	auto text = clipboard_text ();

	// Nothing on the clipboard: the key is not handled
	if (text.empty ())
	{
		return false;
	}

	// Nothing selected: the text goes to the cursor place
	if (selected_ranges.empty ())
	{
		return insert_text (text, cursor_line, cursor_pos);
	}

	// The text replaces every selected range (so it is duplicated when there
	// are several of them): the ranges are processed from the last one to the
	// first, so that the positions of the ranges still to process stay valid
	auto ranges = ordered_ranges (selected_ranges);

	// The replacements of all the ranges form one multi-range edit
	auto undo_start = (int) undo_stack.size ();

	bool replaced_any = false;

	for (auto it = ranges.rbegin (); it != ranges.rend (); ++it)
	{
		int start_line, start_pos, end_line, end_pos;

		if (!normalize_range (*it, &start_line, &start_pos, &end_line, &end_pos))
		{
			continue;
		}

		delete_range (start_line, start_pos, end_line, end_pos);

		*cursor_line = start_line;
		*cursor_pos = start_pos;

		insert_text (text, cursor_line, cursor_pos);

		replaced_any = true;
	}

	chain_undo (undo_start);

	// The selection is consumed by the replacement
	selected_ranges.clear ();
	selection_finalized = true;

	// The selection held nothing to replace: the text goes to the cursor place
	if (!replaced_any)
	{
		return insert_text (text, cursor_line, cursor_pos);
	}

	return true;
}

bool FileEditor::delete_range (int start_line, int start_pos, int end_line, int end_pos)
{
	auto file = get_file ();

	if (file == nullptr || file->lines.empty ())
	{
		return false;
	}

	// The text of the range goes into the undo operation
	auto removed = range_text (start_line, start_pos, end_line, end_pos);

	auto it = line_iterator (file, start_line);

	// The tail of the first line and the head of the last one merge
	// together, the lines between them disappear; the merged line keeps
	// the newline of the last line of the range
	if (start_line == end_line)
	{
		it->raw_data.erase (start_pos, end_pos - start_pos);
	}
	else
	{
		auto end_it = line_iterator (file, end_line);

		it->raw_data.resize (start_pos);
		it->raw_data += end_it->raw_data.substr (end_pos);
		it->newline = end_it->newline;

		file->lines.erase (std::next (it), std::next (end_it));
	}

	// The edited line may have become the longest one
	file->measure (*it);

	// The undo operation inserts the removed text back
	record_undo
	({
		.type = UndoType::insert,
		.line = start_line,
		.pos = start_pos,
		.text = removed
	});

	// The merged line may be colored differently; after a range spanning
	// several lines the line following it is the first one still trustworthy
	file->recolorize_from (start_line, start_line == end_line ? start_line : start_line + 1);

	return true;
}

bool FileEditor::delete_selection (int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	if (file == nullptr)
	{
		return false;
	}

	// Every selected range is removed, from the last one to the first so
	// that the positions of the ranges still to remove stay valid
	auto ranges = ordered_ranges (selected_ranges);

	// The deletions of all the ranges form one multi-range edit
	auto undo_start = (int) undo_stack.size ();

	bool removed_any = false;
	int first_line = 0;
	int first_pos = 0;

	for (auto it = ranges.rbegin (); it != ranges.rend (); ++it)
	{
		int start_line, start_pos, end_line, end_pos;

		if (!normalize_range (*it, &start_line, &start_pos, &end_line, &end_pos))
		{
			continue;
		}

		delete_range (start_line, start_pos, end_line, end_pos);

		first_line = start_line;
		first_pos = start_pos;
		removed_any = true;
	}

	chain_undo (undo_start);

	// Nothing selected: the plain single-character behavior applies
	if (!removed_any)
	{
		return false;
	}

	// The cursor is left at the place of the first removal
	*cursor_line = first_line;
	*cursor_pos = first_pos;

	// The selection is consumed by the deletion
	selected_ranges.clear ();
	selection_finalized = true;

	return true;
}

bool FileEditor::replace_selection (unsigned int key, int modifiers, int *cursor_line, int *cursor_pos)
{
	// No selection: the typed characters go to the cursor place instead
	if (selected_ranges.empty ())
	{
		return false;
	}

	wchar_t chars[8] = {};
	auto converted = 0;

	auto file = get_file ();

	if (file == nullptr || file->lines.empty () || !typed_chars (key, modifiers, chars, &converted))
	{
		return false;
	}

	// The range oriented from the earlier end to the later one
	auto range = selected_ranges.front ();

	if (pos_less (range.end_line, range.end_pos, range.start_line, range.start_pos))
	{
		std::swap (range.start_line, range.end_line);
		std::swap (range.start_pos, range.end_pos);
	}

	// A selection spanning several lines is replaced by its deletion
	// followed by the plain insertion: the single replace undo operation
	// does not span several lines, and neither does the typed text with a
	// newline in it
	bool multiline = range.start_line != range.end_line;

	for (int i = 0; !multiline && i < converted; i++)
	{
		multiline = chars[i] == L'\r' || chars[i] == L'\n';
	}

	if (multiline)
	{
		int start_line, start_pos, end_line, end_pos;

		if (!normalize_range (range, &start_line, &start_pos, &end_line, &end_pos))
		{
			return false;
		}

		// The deletion and the insertion of the replacement are undone
		// together
		auto undo_start = (int) undo_stack.size ();

		delete_range (start_line, start_pos, end_line, end_pos);

		*cursor_line = start_line;
		*cursor_pos = start_pos;

		// The range is consumed by the replacement
		selected_ranges.erase (selected_ranges.begin ());
		selection_finalized = true;

		auto inserted = insert_typed_char (key, modifiers, cursor_line, cursor_pos);

		chain_undo (undo_start);

		return inserted;
	}

	// The single-line replacement: the selection content is erased and the
	// typed characters take its place, all on the same line
	auto line = max (0, min (range.start_line, (int) file->lines.size () - 1));
	auto it = line_iterator (file, line);

	auto start = max (0, min (range.start_pos, (int) it->raw_data.size ()));
	auto end = max (start, min (range.end_pos, (int) it->raw_data.size ()));

	std::string inserted;
	auto removed = it->raw_data.substr (start, end - start);

	it->raw_data.erase (start, end - start);

	for (int i = 0; i < converted; i++)
	{
		auto utf8 = maxy::strings::wchartoutf8 (std::wstring { chars[i] });

		it->raw_data.insert ((size_t) start + inserted.size (), utf8);
		inserted += utf8;
	}

	// The edited line may have become the longest one
	file->measure (*it);

	// The cursor stands just past the inserted characters
	*cursor_line = line;
	*cursor_pos = start + (int) inserted.size ();

	// The selection is consumed by the replacement
	selected_ranges.erase (selected_ranges.begin ());
	selection_finalized = true;

	// The undo puts the replaced characters back in place of the inserted
	// ones
	record_undo
	({
		.type = UndoType::replace,
		.line = line,
		.pos = start,
		.text = inserted,
		.removed = removed
	});

	// The replaced characters may have changed how the line is colored
	file->recolorize_from (line);

	return true;
}

bool FileEditor::undo_last (int *cursor_line, int *cursor_pos)
{
	if (undo_stack.empty ())
	{
		return false;
	}

	// The operations of one multi-range edit form a chain: while the applied
	// operation is chained to the previous one, the undo continues with it
	bool undo_more = true;

	while (undo_more && !undo_stack.empty ())
	{
		auto op = undo_stack.back ();
		undo_stack.pop_back ();

		if (op.type == UndoType::insert)
		{
			apply_undo_insert (op, cursor_line, cursor_pos);
		}
		else if (op.type == UndoType::replace)
		{
			apply_undo_replace (op, cursor_line, cursor_pos);
		}
		else if (op.type == UndoType::raw)
		{
			apply_undo_raw (op, cursor_line, cursor_pos);
		}
		else
		{
			apply_undo_remove (op, cursor_line, cursor_pos);
		}

		undo_more = op.chain;
	}

	return true;
}

void FileEditor::discard_changes ()
{
	auto file = get_file ();
	auto full_path = get_full_path ();

	// A change encoding operation cannot be undone; the original content is
	// on disk in the encoding it had before the change
	if (encoding_changed && file != nullptr && !full_path.empty ())
	{
		// Restore by reinterpreting the on-disk bytes in the original encoding
		if (!file->reinterpret_encoding (encoding_before_change, false))
		{
			return;
		}

		clear_undo ();

		// The encoding of the file on disk did not change, so the stored one
		// must be the original as well
		auto persistent = current_display != nullptr ? current_display->get_persistent_context () : nullptr;

		if (persistent != nullptr)
		{
			auto key = std::string { "encoding:" } + maxy::strings::wchartoutf8 (full_path);
			auto stored = persistent->get<int> (key, [this] () { return new int { encoding_before_change }; });
			*stored = encoding_before_change;
		}

		// Reset the view to the start
		if (current_display != nullptr && current_display->get_persistent_context () != nullptr)
		{
			auto top = get_file_top_line (full_path);
			auto left = get_file_left_column (full_path);
			auto cursor_line = get_file_cursor_line (full_path);
			auto cursor_pos = get_file_cursor_pos (full_path);

			*top = 0;
			*left = 0;
			*cursor_line = 0;
			*cursor_pos = 0;
		}

		clear_selection ();

		auto path = get_focused_path ();
		redraw_all (path != nullptr ? *path : std::string {});

		return;
	}

	// The undo operations move the cursor as they are applied, which must
	// not affect the actual cursor of the session
	int unused_line = 0;
	int unused_pos = 0;

	// The operations are applied from the most recent one down to the first
	// one, which unwinds the content to its original state
	while (undo_last (&unused_line, &unused_pos))
	{
	}

	update_pending_changes ();
}

void FileEditor::apply_undo_raw (const UndoOperation &op, int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	if (file == nullptr || !file->is_raw_editing ())
	{
		return;
	}

	auto &raw = file->raw_buffer ();
	auto offset = (size_t) min (op.raw_offset, (std::uint64_t) raw.size ());

	// The bytes the edit has inserted go away, the replaced ones come back
	auto inserted_length = min (op.raw_inserted.size (), raw.size () - offset);
	raw.erase (offset, inserted_length);
	raw.insert (offset, op.raw_removed);

	// The hex cursor returns to the place of the operation, in the domain
	// it was made in
	hex_cursor = (std::int64_t) offset;
	hex_cursor_text = op.raw_text;
	hex_cursor_digit = 0;

	// The text coordinates are not used by the hex editing, but the caller
	// expects them to be set
	*cursor_line = 0;
	*cursor_pos = 0;

	hex_view.clear_selection ();
}

void FileEditor::apply_undo_insert (const UndoOperation &op, int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	if (file == nullptr)
	{
		return;
	}

	// Empty lines are appended so that the place of the insert exists
	while (op.line >= (int) file->lines.size ())
	{
		file->lines.push_back ({ {}, file->newline });
	}

	auto it = line_iterator (file, op.line);
	auto place = (size_t) max (0, min (op.pos, (int) it->raw_data.size ()));

	// The tail of the line goes after the inserted text, keeping the
	// original newline of the line
	auto tail = it->raw_data.substr (place);
	auto tail_newline = it->newline;
	it->raw_data.resize (place);

	auto line_index = op.line;
	auto end_line = op.line;
	auto end_pos = 0;

	// The text is inserted chunk by chunk, the newlines in it split the
	// line; the separators created by the insertion are the actual newline
	// of the file, the last chunk line keeps the newline of the tail
	for (size_t chunk_start = 0; ; )
	{
		auto nl = op.text.find ('\n', chunk_start);
		auto chunk_end = nl == std::string::npos ? op.text.size () : nl;

		it->raw_data += op.text.substr (chunk_start, chunk_end - chunk_start);
		it->newline = nl == std::string::npos ? tail_newline : file->newline;

		// The edited line may have become the longest one
		file->measure (*it);

		end_line = line_index;
		end_pos = (int) it->raw_data.size ();

		if (nl == std::string::npos)
		{
			break;
		}

		// The empty line for the next chunk: the explicit FileLine value,
		// since a bare {} would bind to the initializer_list overload of
		// insert and insert nothing
		it = file->lines.insert (std::next (it), FileLine {});
		line_index++;
		chunk_start = nl + 1;
	}

	it->raw_data += tail;
	file->measure (*it);

	// The cursor is placed just past the inserted text
	*cursor_line = end_line;
	*cursor_pos = end_pos;

	// The inserted lines and the split line may be colored differently; the
	// line after the last inserted one is the first one the undo did not touch
	file->recolorize_from (op.line, *cursor_line + 1);
}

void FileEditor::apply_undo_remove (const UndoOperation &op, int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	if (file == nullptr || file->lines.empty ())
	{
		return;
	}

	// The range is clamped to the loaded content
	auto size = (int) file->lines.size ();
	auto start_line = max (0, min (op.start_line, size - 1));
	auto end_line = max (start_line, min (op.end_line, size - 1));

	auto it = line_iterator (file, start_line);
	auto start_pos = max (0, min (op.start_pos, (int) it->raw_data.size ()));

	if (start_line == end_line)
	{
		it->raw_data.erase (start_pos, max (0, op.end_pos - start_pos));
	}
	else
	{
		auto end_it = line_iterator (file, end_line);
		auto end_pos = max (0, min (op.end_pos, (int) end_it->raw_data.size ()));

		// The head of the first line and the tail of the last line of the
		// range merge together, the lines between them disappear; the
		// merged line keeps the newline of the last line of the range
		it->raw_data.resize (start_pos);
		it->raw_data += end_it->raw_data.substr (end_pos);
		it->newline = end_it->newline;

		file->lines.erase (std::next (it), std::next (end_it));

		// The merged line may have become the longest one
		file->measure (*it);
	}

	// The cursor is placed at the beginning of the removed range
	*cursor_line = start_line;
	*cursor_pos = start_pos;

	// The merged line may be colored differently; after a range spanning
	// several lines the following line is the first one still trustworthy
	file->recolorize_from (start_line, start_line == end_line ? start_line : start_line + 1);
}

void FileEditor::apply_undo_replace (const UndoOperation &op, int *cursor_line, int *cursor_pos)
{
	auto file = get_file ();

	if (file == nullptr || op.line < 0 || op.line >= (int) file->lines.size ())
	{
		return;
	}

	auto it = line_iterator (file, op.line);
	auto place = (size_t) max (0, min (op.pos, (int) it->raw_data.size ()));
	auto inserted_length = min ((int) op.text.size (), (int) it->raw_data.size () - (int) place);

	// The inserted text is removed and the original text is put back in its
	// place
	it->raw_data.erase (place, inserted_length);
	it->raw_data.insert (place, op.removed);

	// The line may have become the longest one
	file->measure (*it);

	// The cursor is placed at the beginning of the replacement
	*cursor_line = op.line;
	*cursor_pos = (int) place;

	// The replaced characters may have changed how the line is colored
	file->recolorize_from (op.line);
}

void FileEditor::save_changes ()
{
	auto file = get_file ();

	if (file != nullptr && file->save ())
	{
		// The file on disk now uses the current encoding, so it may be
		// remembered for the next opening
		store_encoding ();

		encoding_changed = false;
		encoding_before_change = file->get_code_page ();

		// The saved content matches the current undo stack state: any
		// further edit or undo application makes the file edited again
		saved_undo_stack_size = (int) undo_stack.size ();
		update_pending_changes ();
	}
}

// The file name of the given path: the part after the last separator
static std::wstring path_file_name (const std::wstring &path)
{
	auto pos = path.find_last_of (L"\\/");

	return pos == std::wstring::npos ? path : path.substr (pos + 1);
}

// The directory part of the given path: everything before the last
// separator; empty when the path holds none
static std::wstring path_directory (const std::wstring &path)
{
	auto pos = path.find_last_of (L"\\/");

	return pos == std::wstring::npos ? L"" : path.substr (0, pos);
}

// Save the current content of the file to the given path; on success the
// session switches to the file just written, which counts as saved while
// the undo stack is kept
void FileEditor::save_as (const std::wstring &target)
{
	auto file = get_file ();

	// The session switches only to a file that has actually been written
	if (file == nullptr || current_context == nullptr || !file->save_as (target))
	{
		return;
	}

	// The directory and the plain name of the written file become the new
	// working file, so the next redraw loads it from disk the same way the
	// file manager opens a file
	auto directory = path_directory (target);

	if (!directory.empty ())
	{
		current_context->set ("edit-pwd", new std::wstring { directory });
	}

	current_context->set ("edit-target", new std::wstring { path_file_name (target) });

	// The file on disk now uses the current encoding, so it may be
	// remembered for the next opening
	store_encoding ();

	encoding_changed = false;
	encoding_before_change = file->get_code_page ();

	// The saved content matches the current undo stack state: any further
	// edit or undo application makes the file edited again. The stack is
	// kept, so the session may still be undone back across the save
	saved_undo_stack_size = (int) undo_stack.size ();
	update_pending_changes ();
}

// The given path points at the file currently being edited when it matches
// the full path of it, case-insensitively
bool FileEditor::is_current_file (const std::wstring &path)
{
	auto full_path = get_full_path ();

	return !full_path.empty () && !path.empty ()
		&& maxy::strings::tolower (path) == maxy::strings::tolower (full_path);
}

void FileEditor::switch_encoding (int code_page)
{
	if (current_context == nullptr || current_display == nullptr)
	{
		return;
	}

	auto file = get_file ();

	if (file == nullptr)
	{
		return;
	}

	auto current_code_page = file->get_code_page ();

	// The single Ucs-16 entry stands for both byte orders, so selecting it on
	// a big-endian file must not convert the content
	if (current_code_page == code_page || (code_page == 1200 && current_code_page == 1201))
	{
		return;
	}

	auto pending = get_pending_changes ();
	auto has_changes = pending != nullptr && *pending;

	// The unsaved edits are encoded back in the previous encoding first;
	// without them the original bytes are read from the file again
	if (!file->reinterpret_encoding (code_page, has_changes))
	{
		return;
	}

	auto full_path = get_full_path ();

	// The selected encoding is remembered per file, so reopening the file
	// uses it again
	store_encoding ();

	// The undo operations describe the content in the previous encoding, so
	// they cannot be applied to the reinterpreted text. Unsaved changes stay
	// pending until the file is saved in the selected encoding.
	undo_stack.clear ();
	saved_undo_stack_size = has_changes ? -1 : 0;
	update_pending_changes ();

	// The selection positions are in the previous byte coordinates
	clear_selection ();
	clamp_positions_after_content_change ();

	auto path = get_focused_path ();

	redraw_all (path != nullptr ? *path : std::string {});
}

void FileEditor::change_encoding (int code_page)
{
	if (current_context == nullptr || current_display == nullptr || !*get_is_editing ())
	{
		return;
	}

	auto file = get_file ();

	if (file == nullptr || file->get_code_page () == code_page)
	{
		return;
	}

	// The change encoding operation cannot be undone, so it keeps the code
	// page the file on disk uses for the case the changes are discarded
	if (!encoding_changed)
	{
		encoding_before_change = file->get_code_page ();
	}

	if (!file->change_encoding (code_page))
	{
		return;
	}

	// The undo operations describe the text before the conversion and cannot
	// be applied to the transcoded text, so they are dropped. The conversion
	// itself is an edit that cannot be undone either: the saved marker is set
	// to an unreachable value, which keeps the file marked as changed
	undo_stack.clear ();
	saved_undo_stack_size = -1;
	encoding_changed = true;
	update_pending_changes ();

	// The selection positions are in the old byte coordinates
	clear_selection ();
	clamp_positions_after_content_change ();

	// The encoding is not stored yet: if the file is closed without saving,
	// the encoding on disk stays the original one
	auto path = get_focused_path ();

	redraw_all (path != nullptr ? *path : std::string {});
}

void FileEditor::store_encoding ()
{
	auto file = get_file ();
	auto full_path = get_full_path ();

	if (file == nullptr || full_path.empty () || current_display == nullptr)
	{
		return;
	}

	auto persistent = current_display->get_persistent_context ();

	if (persistent == nullptr)
	{
		return;
	}

	auto key = std::string { "encoding:" } + maxy::strings::wchartoutf8 (full_path);
	auto stored = persistent->get<int> (key, [file] () { return new int { file->get_code_page () }; });

	*stored = file->get_code_page ();
}

// Clamp the visible window (its top line and left column) to the content
// bounds of the given file
void FileEditor::clamp_viewport (File *file, int *top, int *left, int visible_width, int visible_height)
{
	auto line_count = file != nullptr ? file->get_line_count () : UNKNOWN_LINE_COUNT;

	if (line_count != UNKNOWN_LINE_COUNT)
	{
		*top = min (*top, max (0, line_count - visible_height));
	}

	*top = max (*top, 0);
	*left = min (*left, max (0, file != nullptr ? (int) file->longest_expanded - visible_width : 0));
	*left = max (*left, 0);
}

void FileEditor::clamp_positions_after_content_change ()
{
	auto file = get_file ();
	auto full_path = get_full_path ();

	if (file == nullptr || full_path.empty () || current_display == nullptr
		|| current_display->get_persistent_context () == nullptr)
	{
		return;
	}

	auto line_count = file->get_line_count ();
	auto top = get_file_top_line (full_path);
	auto left = get_file_left_column (full_path);
	auto cursor_line = get_file_cursor_line (full_path);
	auto cursor_pos = get_file_cursor_pos (full_path);

	if (line_count > 0)
	{
		*cursor_line = min (max (*cursor_line, 0), line_count - 1);
		*cursor_pos = min (max (*cursor_pos, 0), file_line_length (file, *cursor_line));
		*top = min (max (*top, 0), line_count - 1);

		// The byte position came from the previous encoding: it must not
		// land in the middle of a character of the reinterpreted line
		auto it = file->lines.begin ();
		std::advance (it, *cursor_line);

		auto &raw = it->raw_data;

		while (*cursor_pos > 0 && *cursor_pos < (int) raw.size ()
			&& ((unsigned char) raw[*cursor_pos] & 0xC0) == 0x80)
		{
			(*cursor_pos)--;
		}
	}
	else
	{
		*cursor_line = 0;
		*cursor_pos = 0;
		*top = 0;
	}

	*left = max (*left, 0);
}

void FileEditor::show_guard_modal (const std::string &action)
{
	if (current_display == nullptr || current_context == nullptr)
	{
		return;
	}

	// The action to proceed with when the changes are saved or discarded
	current_context->set ("guard-action", new std::string { action });

	std::vector<::Wenv::Display::ModalButton> buttons =
	{
		{ L"Save the changes", guard_save },
		{ L"Discard the changes", guard_discard },
		{ L"Cancel", nullptr }
	};

	current_display->show_modal
	(
		"guard",
		L"Warning",
		L"There are unsaved changes, what do you want to do?",
		buttons,
		::Wenv::Display::Palette::Warning_element_color,
		::Wenv::Display::Palette::Warning_element_color,
		::Wenv::Display::Palette::Warning_element_color
	);
}

// Whether the given path exists, as a file or as a directory
static bool path_exists (const std::wstring &path)
{
	return GetFileAttributesW (path.c_str ()) != INVALID_FILE_ATTRIBUTES;
}

// The target path of a "Save as": a drive-lettered name is taken as the path
// itself, a rooted name belongs to the drive of the working directory, a
// bare file name points next to the edited file
static std::wstring make_save_as_path (const std::wstring &pwd, const std::wstring &name)
{
	if (name.size () >= 2 && name[1] == L':')
	{
		return name;
	}

	if (!name.empty () && name[0] == L'\\')
	{
		// A rooted name sits on the drive of the working directory
		auto drive = pwd.size () >= 2 && pwd[1] == L':' ? pwd.substr (0, 2) : L"";

		return drive + name;
	}

	auto path = pwd;

	if (path.back () != L'\\' && path.back () != L'/')
	{
		path += L"\\";
	}

	return path + name;
}

// The command of the Overwrite button of the "Save as" confirmation: the
// content is written to the target remembered in the editor context
static void save_as_modal_overwrite (::Wenv::Display::Display *display)
{
	auto ctx = display != nullptr ? display->get_context ("file-editor") : nullptr;
	auto editor = get_editor_app (display);
	auto target = ctx != nullptr ? ctx->get<std::wstring> ("save-as-target") : nullptr;

	if (editor != nullptr && target != nullptr && !target->empty ())
	{
		editor->save_as (*target);
	}
}

// Show the confirmation asked for when the target of a "Save as" already
// exists: the overwrite proceeds only after it is approved
static void show_save_as_confirm_modal (::Wenv::Display::Display *display, const std::wstring &target)
{
	std::vector<::Wenv::Display::ModalButton> buttons =
	{
		{ L"Overwrite", save_as_modal_overwrite },
		{ L"Cancel", nullptr }
	};

	display->show_modal
	(
		"guard",
		L"Save as",
		L"Are you sure you want to overwrite the file \"" + target + L"\"?",
		buttons,
		::Wenv::Display::Palette::Warning_element_color,
		::Wenv::Display::Palette::Warning_element_color,
		::Wenv::Display::Palette::Default_color
	);
}

// The command of the Save button of the "Save as" modal: the content is
// written to the file name typed into the text input box
static void save_as_modal_save (::Wenv::Display::Display *display)
{
	auto ctx = display != nullptr ? display->get_context ("file-editor") : nullptr;
	auto modal = display != nullptr ? display->get_context ("modal") : nullptr;
	auto editor = get_editor_app (display);

	if (ctx == nullptr || modal == nullptr || editor == nullptr)
	{
		return;
	}

	auto input = modal->get<std::wstring> ("modal-text-input");
	auto pwd = ctx->get<std::wstring> ("edit-pwd");

	// An empty name has nothing to save to
	if (input == nullptr || input->empty () || pwd == nullptr || pwd->empty ())
	{
		return;
	}

	auto target = make_save_as_path (*pwd, *input);

	// The current file under its own name is saved the usual way
	if (editor->is_current_file (target))
	{
		editor->save_changes ();
		return;
	}

	// An existing file is overwritten only after the confirmation; the
	// target is remembered so the answer can act on it
	if (path_exists (target))
	{
		ctx->set ("save-as-target", new std::wstring { target });

		show_save_as_confirm_modal (display, target);
		return;
	}

	editor->save_as (target);
}

// Show the "Save as" modal: the text input prefilled with the name of the
// current file, the Save button writes the content to it
void FileEditor::show_save_as_modal ()
{
	if (current_display == nullptr || current_context == nullptr)
	{
		return;
	}

	// The input starts with the plain name of the current file
	auto name = get_edit_target ();

	std::vector<::Wenv::Display::ModalButton> buttons =
	{
		{ L"Save", save_as_modal_save },
		{ L"Cancel", nullptr }
	};

	current_display->show_modal
	(
		"save-as",
		L"Save as",
		L"Target file name:",
		buttons,
		::Wenv::Display::Palette::Active_element_color,
		::Wenv::Display::Palette::Default_color,
		::Wenv::Display::Palette::Default_color,
		name != nullptr ? *name : std::wstring {}
	);
}

void FileEditor::redraw_all (const std::string &path)
{
	auto apps = get_app_group ();

	if (apps != nullptr)
	{
		for (auto app : *apps)
		{
			app->with_context (current_context)->redraw (path);
		}
	}
}

std::wstring * FileEditor::get_edit_target ()
{
	// No default can be provided for this parameter because it is set
	// from outside (the file manager) when the editor is opened
	return current_context->get<std::wstring> ("edit-target");
}

std::wstring * FileEditor::get_edit_pwd ()
{
	// No default can be provided for this parameter because it is set
	// from outside (the file manager) together with edit-target
	return current_context->get<std::wstring> ("edit-pwd");
}

std::wstring FileEditor::get_full_path ()
{
	return editor_full_path (current_context);
}

std::wstring * FileEditor::get_viewed_path ()
{
	// No default: a missing value means no file has been viewed yet, which
	// makes the first redraw load the requested file
	return current_context->get<std::wstring> ("viewed-path");
}

File * FileEditor::get_file ()
{
	// No default: the file is loaded and stored by the editor itself
	return current_context->get<File> ("file");
}

App * FileEditor::get_status_bar ()
{
	// No default: an absent status bar simply leaves nothing to refresh
	return current_context->get<App> ("status-bar");
}

std::string * FileEditor::get_focused_path ()
{
	// Set by the core when the display is built; no default makes sense here
	return current_context->get<std::string> ("focused-path");
}

std::vector<App *> * FileEditor::get_app_group ()
{
	// No default: a missing group simply means there are no apps to redraw
	return current_context->get<std::vector<App *>> ("app-group");
}

int * FileEditor::get_file_top_line (const std::wstring &full_path)
{
	// The per-file viewport is kept in the persistent context under a key
	// derived from the file path; a freshly opened file starts at the top
	auto per_file_key = std::string { "top-line:" } + maxy::strings::wchartoutf8 (full_path);

	return current_display->get_persistent_context ()->get<int> (per_file_key, [] () { return new int { 0 }; });
}

int * FileEditor::get_file_left_column (const std::wstring &full_path)
{
	// A freshly opened file starts at the leftmost column
	auto per_file_key = std::string { "left-col:" } + maxy::strings::wchartoutf8 (full_path);

	return current_display->get_persistent_context ()->get<int> (per_file_key, [] () { return new int { 0 }; });
}

bool * FileEditor::get_is_editing ()
{
	// Default: a file that has just been opened is viewed, not edited. The
	// state is set from outside (the file manager or the F6 command)
	return current_context->get<bool> ("is_editing", [] () { return new bool { false }; });
}

bool * FileEditor::get_overwrite_mode ()
{
	// Default: the insert mode. The state is reset whenever a file is opened
	// for editing or the editing mode is toggled
	return current_context->get<bool> ("overwrite-mode", [] () { return new bool { false }; });
}

bool * FileEditor::get_file_hex_mode (const std::wstring &full_path)
{
	// The hex view flag is kept per file in the persistent context like the
	// viewport position is, so reopening the file shows it the same way
	auto per_file_key = std::string { "hex-mode:" } + maxy::strings::wchartoutf8 (full_path);

	return current_display->get_persistent_context ()->get<bool> (per_file_key, [] () { return new bool { false }; });
}

int * FileEditor::get_file_hex_top_line (const std::wstring &full_path)
{
	// The hex viewport top line is kept per file as well; a freshly opened
	// hex view starts at the top
	auto per_file_key = std::string { "hex-top-line:" } + maxy::strings::wchartoutf8 (full_path);

	return current_display->get_persistent_context ()->get<int> (per_file_key, [] () { return new int { 0 }; });
}

bool * FileEditor::get_pending_changes ()
{
	// Default: a freshly opened file has no unsaved changes. The flag is
	// shared with the status bar, which shows the unsaved changes marker
	// by it, so the stack itself stays hidden inside the editor
	return current_context->get<bool> ("pending-changes", [] () { return new bool { false }; });
}

void FileEditor::update_pending_changes ()
{
	if (current_context == nullptr)
	{
		return;
	}

	// The file counts as edited while the undo stack size differs from the
	// size it had when the file was saved last
	*get_pending_changes () = (int) undo_stack.size () != saved_undo_stack_size;
}

int * FileEditor::get_file_cursor_line (const std::wstring &full_path)
{
	// The per-file cursor position is kept in the persistent context under
	// keys derived from the file path; a freshly opened file starts with the
	// cursor on the first character of the first line
	auto per_file_key = std::string { "cursor-line:" } + maxy::strings::wchartoutf8 (full_path);

	return current_display->get_persistent_context ()->get<int> (per_file_key, [] () { return new int { 0 }; });
}

int * FileEditor::get_file_cursor_pos (const std::wstring &full_path)
{
	// The cursor position is kept in the raw coordinates of the line, before
	// the tab expansion
	auto per_file_key = std::string { "cursor-pos:" } + maxy::strings::wchartoutf8 (full_path);

	return current_display->get_persistent_context ()->get<int> (per_file_key, [] () { return new int { 0 }; });
}

}
