#pragma once

#include <string>
#include <vector>

namespace Wenv::Apps::Colorizers
{

// The kind of text a colorized range holds. The dummy colorizer only cycles
// through the kinds; real colorizers will use them to pick their colors
enum class ColorRangeType
{
	plain,
	keyword,
	quote,
	number,
	comment
};

// A range of the characters of one line sharing one color. The start and the
// length are the byte offsets in the raw (UTF-8) line the file keeps, the way
// the selection and the cursor positions are. The continuation flags mark the
// ranges that begin on the previous line or end on the next one, so a range
// spanning several lines can be drawn as one while each line keeps its own
// part of it
struct ColorRange
{
	int start = 0;
	int length = 0;
	ColorRangeType type = ColorRangeType::plain;
	std::string color;
	bool continues_from_previous = false;
	bool continues_to_next = false;
};

// The base of the colorizers: the colorization of a line depends on its own
// text and on the last range of the previous line, so an edit can recolorize
// the lines from the edited one on without replaying the whole file
class Colorizer
{
public:
	virtual ~Colorizer () = default;

	// Forget the state of the previous file before its first line is fed
	virtual void reset () {}

	// The color ranges of the given raw (UTF-8) line, in the order of the
	// text. The last range of the previous line (null when the line is the
	// first one) tells whether a range continues onto this line: the
	// colorizer continues it from the beginning of the line when it can
	virtual std::vector<ColorRange> colorize (const std::string &line, const ColorRange *previous_range) = 0;
};

// Build the map of the colorizers of the known file extensions; called once
// at the application startup and safe to call again
void initialize ();

// The colorizer registered for the extension of the given path, or nullptr
// when the extension has none
Colorizer * colorizer_for_path (const std::wstring &path);

} // namespace Wenv::Apps::Colorizers
