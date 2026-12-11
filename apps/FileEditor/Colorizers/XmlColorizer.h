#pragma once

#include <string>
#include <vector>
#include "../Colorizer.h"

namespace Wenv::Apps::Colorizers
{

// A simple XML colorizer. It recognizes the markup names (the tag and the
// attribute names, the preamble tag included), the attribute values, the
// comments and the CDATA sections; everything else keeps the default color.
// The document is not checked for syntactic correctness. The state is carried
// between the lines through the last range of the previous one, so a tag, an
// attribute value, a comment or a CDATA section may span several lines
class XmlColorizer : public Colorizer
{
public:
	// The part of the document the colorizer is in at the beginning of a line
	// or right after a complete construct
	enum class State
	{
		Text,
		Tag,
		DoubleQuotedValue,
		SingleQuotedValue,
		Comment,
		CData
	};

	std::vector<ColorRange> colorize (const std::string &line, const ColorRange *previous_range) override;

private:
	// Flush the text in [start, end) of the given state into the result
	static void flush_range (std::vector<ColorRange> &ranges, State state, int start, int end, bool continues_from_previous, bool continues_to_next = false);
};

} // namespace Wenv::Apps::Colorizers
