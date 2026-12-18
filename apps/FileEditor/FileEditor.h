#pragma once
#include <string>
#include <vector>
#include "../App.h"
#include "HexView.h"

namespace Wenv::Apps
{

class File;

// Toggle the editing mode flag of the file editor kept in the given context
void toggle_editing_mode (::Wenv::Context *context);

// The full path of the file being edited as assembled from the working
// directory and the target kept in the given context; empty when either is
// missing
std::wstring editor_full_path (::Wenv::Context *context);

// The F4 command of the editor: switch the view between the text and the
// hex representation of the file; the file itself is not touched
void editor_toggle_hex_mode (::Wenv::Display::Display *display, ::Wenv::Context *context);

// Drop the undo stack of the file editor kept behind the given context
void clear_undo (::Wenv::Context *context);

// The F6 command of the editor: toggle the editing mode, asking what to do
// with the unsaved changes when leaving the editing mode
void editor_toggle_editing (::Wenv::Display::Display *display, ::Wenv::Context *context);

// The F10 command of the editor: close the editor, asking what to do with
// the unsaved changes when there are any
void editor_exit (::Wenv::Display::Display *display, ::Wenv::Context *context);

// The F2 command of the editor: save the file keeping the undo stack; does
// nothing outside the editing mode
void editor_save (::Wenv::Display::Display *display, ::Wenv::Context *context);

// The Shift+F2 command of the editor: show the "Save as" modal asking where
// to save the file; does nothing outside the editing mode
void editor_save_as (::Wenv::Display::Display *display, ::Wenv::Context *context);

// Reinterpret the current file content in the given code page without saving
// it; the file editor of the display is used, nothing happens without one
void editor_switch_encoding (::Wenv::Display::Display *display, int code_page);

// Change the encoding of the current file content, losing the characters the
// selected code page cannot represent; the file is not saved, but the change
// counts as an unsaved edit. Only the editing mode can change the encoding
void editor_change_encoding (::Wenv::Display::Display *display, int code_page);

// The kind of the undo operation: removing a text range (reverting an
// insertion), inserting text back (reverting a removal), putting the
// original text back in place of the inserted one (reverting a replacement)
// or putting a range of the raw file bytes back (reverting a byte-level
// edit of the hex mode)
enum class UndoType { remove, insert, replace, raw };

// A single undo operation: the action that reverts one editing input
struct UndoOperation
{
	UndoType type = UndoType::remove;

	// The remove operation: the range of lines and symbols to remove, from
	// (start_line, start_pos) to (end_line, end_pos); the end position is
	// just past the removed text
	int start_line = 0;
	int start_pos = 0;
	int end_line = 0;
	int end_pos = 0;

	// The insert operation: the place in the file and the text to insert
	// back; the text may span several lines
	int line = 0;
	int pos = 0;
	std::string text;

	// The replace operation: text holds the text inserted in the place and
	// removed the original text it has replaced; neither spans several lines
	std::string removed;

	// The raw operation: the byte offset in the file content, the bytes the
	// edit has replaced and the bytes it has put in their place; either
	// string may be empty, and their lengths may differ. The text domain
	// flag restores the column of the hex cursor the edit was made in
	std::uint64_t raw_offset = 0;
	std::string raw_removed;
	std::string raw_inserted;
	bool raw_text = false;

	// True when the operation is a part of a multi-range edit recorded as a
	// chain: undoing it must also undo the operation before it in the stack
	// (which in turn may be chained further)
	bool chain = false;
};

// A range of the selected file characters: from (start_line, start_pos)
// inclusive to (end_line, end_pos) exclusive, the same coordinates the
// removal undo operations use; while the range is being made the end may
// precede the beginning, which selects nothing
struct SelectedRange
{
	int start_line = 0;
	int start_pos = 0;
	int end_line = 0;
	int end_pos = 0;
};

class FileEditor : public App
{
	// The per-parameter accessors to the current context. They keep the
	// application data behind named methods so the defaults are defined in
	// one place (see the .cpp).
	std::wstring * get_edit_target ();
	std::wstring * get_edit_pwd ();
	std::wstring * get_viewed_path ();
	File * get_file ();
	App * get_status_bar ();
	std::string * get_focused_path ();
	std::vector<App *> * get_app_group ();
	bool * get_is_editing ();
	bool * get_overwrite_mode ();

	// The per-file hex view flag and the hex viewport top line, kept in the
	// persistent context under the keys derived from the file path
	bool * get_file_hex_mode (const std::wstring &full_path);
	int * get_file_hex_top_line (const std::wstring &full_path);

	// Update the func menu command names to follow the current mode of the
	// editor: the editing-mode-only commands exist while editing, the hex
	// view keeps only its own ones
	void update_func_menu (bool is_editing, bool hex_mode);

	// Draw the hex view of the file: the table of the raw file bytes, with
	// the byte cursor while the editing mode is on. Updates the status bar
	// as well
	void draw_hex_view (const std::string &path, const std::wstring &full_path, ::Wenv::Display::Rect area, File *file);

	// The file byte offset the given position of the hex view points at for
	// the given selection domain: the position is mapped by the column of
	// the domain, clamped into it, so a drag that has left the area keeps
	// selecting the edge bytes
	std::int64_t hex_mouse_offset (bool text_domain, ::Wenv::Display::Rect area, int hex_top, ::Wenv::Display::Pos position);

	// Start the hex editing over the given file: the current content is
	// serialized into the raw buffer of the file, which becomes the
	// authoritative content. The undo stack of the other mode is dropped,
	// since its operations describe the text lines and not the bytes
	void begin_hex_editing (File *file);

	// Stop the hex editing: the raw buffer is decoded back into the text
	// lines and the undo operations of the byte-level edits are dropped
	void end_hex_editing (File *file);

	// Drop the undo stack, keeping the unsaved changes state it implies
	void drop_undo_keep_pending ();

	// Keep the hex cursor within the content bounds of the given file and
	// snap it to a character boundary in the text domain (an even byte for
	// the Ucs-16 content, the lead byte of the utf-8 sequence otherwise)
	void clamp_hex_cursor (File *file);

	// The byte length of the character starting at the given offset of the
	// raw content in the encoding of the given file; one for a position
	// past the end of the content
	int hex_char_length (File *file, std::int64_t offset);

	// The start of the character just before the given offset, or the
	// offset itself at the beginning of the content
	std::int64_t hex_prev_char (File *file, std::int64_t offset);

	// Move the hex cursor by the given number of lines, keeping its domain,
	// digit and the byte within the line
	void move_hex_cursor_vertical (File *file, int delta);

	// Move the hex cursor by one cell in the combined order of the hex and
	// the text domains of a line: the hex digits first, the text characters
	// following them
	void move_hex_cursor_horizontal (File *file, int direction);

	// The key handling of the hex editing mode; false when the key is not
	// a cursor movement and changes nothing
	bool handle_hex_edit_key (File *file, ::Wenv::Display::Rect area, unsigned int key, int modifiers);

	// Put the given nibble value (0..15) into the hex digit under the hex
	// cursor and advance to the next digit
	void type_hex_digit (File *file, int digit);

	// Insert the given characters at the hex cursor in the text domain,
	// padding the content with zero bytes when the cursor is past its end;
	// false when there is nothing to insert
	bool insert_hex_text (File *file, const std::wstring &text);

	// Put the character under the hex cursor in the text domain: the
	// overwrite mode replaces the character, the insert mode puts the
	// characters before it
	void type_hex_char (File *file, const std::wstring &text);

	// Remove the character before the hex cursor / under it in the text
	// domain; false when there is nothing to remove
	bool hex_backspace (File *file);
	bool hex_delete (File *file);

	// Record a byte-level undo operation
	void record_raw_undo (std::int64_t offset, std::string removed, std::string inserted);

	// Draw the hex cursor at the position it has in the given viewport
	void draw_hex_cursor (::Wenv::Display::Rect area, int hex_top, File *file);

	// The hex view selection to the windows clipboard: the contiguous hex
	// digits of the selected bytes, or the characters they decode to; false
	// when there is nothing selected to copy
	bool copy_hex_selection ();

	// The unsaved changes flag shared with the status bar: true while the
	// undo stack size differs from the size the file was saved with
	bool * get_pending_changes ();

	// Update the unsaved changes flag according to the saved state marker
	// and the current undo stack size
	void update_pending_changes ();

	// The full path of the currently edited file; empty when no file is
	// being edited (no target or working directory set)
	std::wstring get_full_path ();

	// Remember the current encoding of the file in the persistent context, so
	// reopening the file uses it. Only called once the encoding is on disk
	void store_encoding ();

	// Keep the cursor and the viewport within the content after its layout
	// has changed, and snap the cursor to a character boundary
	void clamp_positions_after_content_change ();

	int * get_file_top_line (const std::wstring &full_path);
	int * get_file_left_column (const std::wstring &full_path);
	int * get_file_cursor_line (const std::wstring &full_path);
	int * get_file_cursor_pos (const std::wstring &full_path);

	// Clamp the visible window (its top line and left column) to the content
	// bounds of the given file
	void clamp_viewport (File *file, int *top, int *left, int visible_width, int visible_height);

	// The editing internals are open to the subclasses, which lets the
	// tests drive the editing and the undo directly
protected:

	// Convert the typed key into its unicode character and insert it into the
	// edited file at the cursor position; returns false when the key produced
	// no text
	bool insert_typed_char (unsigned int key, int modifiers, int *cursor_line, int *cursor_pos);

	// Remove the character just before the cursor, concatenating the line to
	// the previous one when the cursor is at its beginning; returns false
	// when there is nothing to remove
	bool backspace_at_cursor (int *cursor_line, int *cursor_pos);

	// Remove the character at the cursor, concatenating the next line to this
	// one when the cursor is at or past the line end (the trailing newline of
	// the file when the cursor is past the end of file); returns false when
	// there is nothing to remove
	bool delete_at_cursor (int *cursor_line, int *cursor_pos);

	// Remove the whole selection: every selected range is deleted, merging the
	// lines each of them spans into one; the selection is consumed. Returns
	// false when there is nothing selected to remove
	bool delete_selection (int *cursor_line, int *cursor_pos);

	// Replace the first selected range with the characters produced by the
	// typed key; a selection spanning several lines (or a text with a newline
	// in it) is replaced by its deletion followed by the plain insertion.
	// Returns false when there is no selection or the key produces no text
	bool replace_selection (unsigned int key, int modifiers, int *cursor_line, int *cursor_pos);

	// The given range oriented from its earlier end to the later one and
	// clamped to the loaded content; false when the range selects nothing
	bool normalize_range (SelectedRange range, int *start_line, int *start_pos, int *end_line, int *end_pos);

	// The text of the given oriented and clamped range: the tail of its first
	// line, the whole lines between the range ends and the head of the last
	// one, joined with the newline characters
	std::string range_text (int start_line, int start_pos, int end_line, int end_pos);

	// Remove the given oriented and clamped range, recording the undo
	// operation that puts its text back; the cursor is left at the place of
	// the removal. Returns false when the file is not loaded
	bool delete_range (int start_line, int start_pos, int end_line, int end_pos);

	// The text of all the selected ranges: the ranges of the same line are
	// separated by a space when there are characters between them, the ranges
	// of different lines by a newline; empty when there is nothing selected
	std::string selection_text ();

	// The selected text to the windows clipboard; false when there is
	// nothing selected or the clipboard is not available
	bool copy_selection ();

	// Insert the utf-8 text (a clipboard fragment) at the cursor position,
	// which ends up just past the inserted text; the recorded undo operation
	// removes the inserted text again. Returns false when there is nothing
	// to insert
	bool insert_text (const std::string &utf8, int *cursor_line, int *cursor_pos);

	// The clipboard text pasted in place of every selected range (so it is
	// duplicated when there are several of them), or at the cursor when
	// nothing is selected; false when the clipboard holds no text
	bool paste_clipboard (int *cursor_line, int *cursor_pos);

	// Move the cursor to the first character of the nearest word to the left,
	// continuing on the previous lines; stops at the beginning of the file
	void move_word_left (int *cursor_line, int *cursor_pos);

	// Move the cursor to the first character of the nearest word to the right,
	// continuing on the next lines; stops at the end of the file
	void move_word_right (int *cursor_line, int *cursor_pos);

	// The hex view of the current file: reads the file bytes from disk
	// while the hex mode is on, or from the raw buffer of the file while
	// the hex editing is on
	HexView hex_view;

	// True while the last redraw has shown the hex view: switching between
	// the views drops the selection of the other one
	bool hex_shown = false;

	// True while the hex editing is on: the raw buffer of the file is the
	// authoritative content and the hex table shows it with the cursor
	bool hex_editing_active = false;

	// The hex editing cursor: the domain (the text column when true), the
	// byte offset in the raw content and the hex digit within the byte (0
	// for the high one). The offset may point past the end of the content
	// in the text domain, where the input pads it with zero bytes
	bool hex_cursor_text = false;
	int hex_cursor_digit = 0;
	std::int64_t hex_cursor = 0;

	// The undo stack of the current editing session: the operations that
	// revert the inputs made so far, the most recent last
	std::vector<UndoOperation> undo_stack;

	// The undo stack size at the time the file was saved last: the file
	// counts as edited while the current stack size differs from it. An
	// edit made after the stack has been undone below the saved state sets
	// the marker to -1, since that state cannot be reached by undoing
	// anymore; a freshly opened file starts unedited
	int saved_undo_stack_size = 0;

	// True when the content was transcoded by the change encoding command.
	// Its undo stack is empty, so discarding reloads the file from disk
	bool encoding_changed = false;

	// The code page the current text was decoded with before the first change
	// encoding of the session, used to decode the disk bytes when the change
	// is discarded
	int encoding_before_change = 65001;

	// Record the undo operation of a single edit, keeping the saved state
	// marker up to date
	void record_undo (UndoOperation op);

	// Chain the undo operations recorded after the given stack size to the
	// first one of them: undoing a chained operation continues with the
	// previous one, so the whole multi-range edit is undone at once
	void chain_undo (int first);

	// Apply the last undo operation and drop it, continuing with the chained
	// operations before it while their chain flag is set; returns false when
	// the stack is empty
	bool undo_last (int *cursor_line, int *cursor_pos);

	// The apply functions of the three undo operation kinds
	void apply_undo_insert (const UndoOperation &op, int *cursor_line, int *cursor_pos);
	void apply_undo_remove (const UndoOperation &op, int *cursor_line, int *cursor_pos);
	void apply_undo_replace (const UndoOperation &op, int *cursor_line, int *cursor_pos);
	void apply_undo_raw (const UndoOperation &op, int *cursor_line, int *cursor_pos);

	// The selected character ranges of the file; the keyboard and the mouse
	// manipulate the first one of the list
	std::vector<SelectedRange> selected_ranges;

	// The ranges of the matches of the last search and the index of the one
	// currently selected; empty when no search has been run
	std::vector<SelectedRange> search_matches;
	int search_current = -1;

	// Bring the current search match into view: the editing mode moves the
	// cursor to it (the viewport follows the cursor), the viewing one scrolls
	// the viewport to it
	void reveal_search_match ();

	// True while no keyboard selection is in progress: the next
	// shift-assisted cursor movement drops the first range and starts a new
	// one instead of moving the ends of it
	bool selection_finalized = true;

	// True while the mouse drag selection is in progress: the left button
	// went down on a character and has not been released yet
	bool mouse_selecting = false;

	// The character the drag selection has started on: the far end of the
	// selection, the other one follows the mouse
	int drag_anchor_line = 0;
	int drag_anchor_pos = 0;

	// Account for a cursor movement from the old position to the new one
	// made with the shift key down: the ends of the selection in progress
	// follow the cursor, the finished one is replaced by a new range
	void extend_selection (int old_line, int old_pos, int new_line, int new_pos);

	// Finish the keyboard selection: the shift key has been released; an
	// empty first range selects nothing and is dropped
	void finalize_selection ();

	// Begin the mouse drag selection: the character under the given position
	// becomes the anchor end of the selection, its other end follows the
	// subsequent drags; no range is created until the drag moves
	void begin_mouse_drag (int *top, int *left, int tab_width, ::Wenv::Display::Pos position);

	// The common reaction of the viewer and the editor to the plain press
	// of the left mouse button on a character: the finished selection is
	// cleared by it, the empty one is started as the drag selection; a
	// keyboard selection still in progress is left alone. Returns false
	// when the press changes nothing (the shift-assisted one is not
	// answered here at all)
	bool mouse_press_selection (int modifiers, int *top, int *left, int tab_width, ::Wenv::Display::Pos position);

public:
	FileEditor (const std::wstring &n) : App { n } {}

	// Drop the undo operations of the editing session, which also resets
	// the saved state marker and the encoding change flag: a fresh session
	// starts over an unedited file
	void clear_undo () { undo_stack.clear (); saved_undo_stack_size = 0; encoding_changed = false; update_pending_changes (); }

	// Forget the selection: used when a new file is opened and when the
	// current one is closed
	void clear_selection () { selected_ranges.clear (); selection_finalized = true; mouse_selecting = false; }

	// True when the current file is shown in the hex view
	bool is_hex_mode ();

	// Run the regex over the whole content of the file: the first match
	// becomes the selection and is scrolled into view. Returns the number of
	// matches; a negative result means the regex is invalid and nothing was
	// changed
	int search_run (const std::wstring &pattern, bool case_insensitive);

	// Move the selection to the next (direction 1) or previous (direction -1)
	// match, wrapping around the ends of the match list
	void search_step (int direction);

	// Make every match of the last search a selected range
	void search_select_all ();

	// Drop the matches of the last search and the selection they made
	void search_clear ();

	// The number of the matches of the last search and the index of the one
	// currently selected (-1 when there are none)
	int search_current_index () const { return search_current; }

	// Discard all the changes of the session by applying the whole undo
	// stack, emptying it in the process
	void discard_changes ();

	// Save the current content of the file to disk; the undo stack is kept
	// so the session continues, and the file counts as edited again as
	// soon as anything is edited or undone
	void save_changes ();

	// Save the current content of the file to the given path; on success
	// the session switches to the file just written, which counts as saved
	// while the undo stack is kept
	void save_as (const std::wstring &target);

	// True when the given path points at the file currently being edited
	// (the paths are compared case-insensitively, the way Windows matches
	// them)
	bool is_current_file (const std::wstring &path);

	// Show the "Save as" modal: the text input prefilled with the name of
	// the current file, the Save button writes the content to it
	void show_save_as_modal ();

	// Reinterpret the file content in the given code page without writing it;
	// unsaved edits are first encoded back in the previous encoding
	void switch_encoding (int code_page);

	// Change the encoding of the file content without writing it: the text is
	// converted to the selected encoding and back, losing unrepresentable
	// characters. The undo stack is cleared and the file counts as changed
	void change_encoding (int code_page);

	// Show the unsaved changes guard modal that proceeds with the given
	// action ("exit" or "view") when the changes are saved or discarded
	void show_guard_modal (const std::string &action);

	virtual void draw (::Wenv::Display::Display &display, const std::string &path, ::Wenv::Display::Rect client_area) override;
	virtual void redraw (const std::string &path) override;
	virtual bool handle_click (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers) override;
	virtual bool handle_keydown (unsigned int key, int modifiers) override;
	virtual bool handle_keyup (unsigned int key, int modifiers) override;
	virtual bool handle_mouse_drag (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers) override;
	virtual bool handle_mouse_wheel (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int direction, int modifiers) override;

	void redraw_all (const std::string &path);
};

}
