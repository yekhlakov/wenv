#include <cctype>
#include <string>
#include <vector>
#include "../../../display/Palette.h"
#include "XmlColorizer.h"

namespace Wenv::Apps::Colorizers
{

// The characters a tag or an attribute name may contain: the letters, the
// digits, the underscores, the dashes, the dots and the colons. The bytes of
// the non-ASCII characters are taken as name characters too, since the line is
// UTF-8
static bool is_name_char (char c)
{
	auto byte = (unsigned char) c;

	return std::isalnum (byte) != 0
		|| byte == '_' || byte == '-' || byte == '.' || byte == ':'
		|| byte >= 0x80;
}

static const char * color_for_state (XmlColorizer::State state)
{
	// The colors are taken from the palette semantic names
	switch (state)
	{
		case XmlColorizer::State::Tag:                return ::Wenv::Display::Palette::Active_element_color;
		case XmlColorizer::State::DoubleQuotedValue:
		case XmlColorizer::State::SingleQuotedValue:  return ::Wenv::Display::Palette::Quote_element_color;
		case XmlColorizer::State::Comment:            return ::Wenv::Display::Palette::Dark_element_color;
		case XmlColorizer::State::CData:              return ::Wenv::Display::Palette::Warning_element_color;
		default:                                       return ::Wenv::Display::Palette::Default_color;
	}
}

// There are no dedicated range kinds for the warning and the second quote
// style, so the type together with the color identify the state the next line
// continues; a single-quoted value and a CDATA section both use the number
// type and differ by the quote and the warning colors
static ColorRangeType type_for_state (XmlColorizer::State state)
{
	switch (state)
	{
		case XmlColorizer::State::Tag:                return ColorRangeType::keyword;
		case XmlColorizer::State::DoubleQuotedValue:  return ColorRangeType::quote;
		case XmlColorizer::State::SingleQuotedValue:  return ColorRangeType::number;
		case XmlColorizer::State::Comment:            return ColorRangeType::comment;
		case XmlColorizer::State::CData:              return ColorRangeType::number;
		default:                                       return ColorRangeType::plain;
	}
}

// The state the previous line leaves for this one; the colorizer appends a
// zero-length range of its final state to every line, so that range is the
// previous one for the next line
static XmlColorizer::State state_from_previous (const ColorRange *previous_range)
{
	if (previous_range == nullptr || !previous_range->continues_to_next)
	{
		return XmlColorizer::State::Text;
	}

	switch (previous_range->type)
	{
		case ColorRangeType::comment:
			return XmlColorizer::State::Comment;

		case ColorRangeType::keyword:
			return XmlColorizer::State::Tag;

		case ColorRangeType::quote:
			return XmlColorizer::State::DoubleQuotedValue;

		case ColorRangeType::number:
			return previous_range->color == ::Wenv::Display::Palette::Warning_element_color
				? XmlColorizer::State::CData
				: XmlColorizer::State::SingleQuotedValue;

		default:
			return XmlColorizer::State::Text;
	}
}

void XmlColorizer::flush_range (std::vector<ColorRange> &ranges, State state, int start, int end, bool continues_from_previous, bool continues_to_next)
{
	if (end <= start)
	{
		return;
	}

	ColorRange range;
	range.start = start;
	range.length = end - start;
	range.type = type_for_state (state);
	range.color = color_for_state (state);
	range.continues_from_previous = continues_from_previous;
	range.continues_to_next = continues_to_next;
	ranges.push_back (range);
}

std::vector<ColorRange> XmlColorizer::colorize (const std::string &line, const ColorRange *previous_range)
{
	std::vector<ColorRange> ranges;

	auto length = (int) line.size ();
	auto pos = 0;
	auto state = state_from_previous (previous_range);

	while (pos < length)
	{
		if (state == State::Text)
		{
			// A comment opener paints the whole comment, closing marker included
			if (line.compare (pos, 4, "<!--") == 0)
			{
				auto found = line.find ("-->", (size_t) pos + 4);
				auto closed = found != std::string::npos;
				auto end = closed ? (int) found + 3 : length;

				flush_range (ranges, State::Comment, pos, end, false, !closed);
				pos = end;

				if (!closed)
				{
					state = State::Comment;
					break;
				}

				continue;
			}

			// A CDATA opener paints the whole section, the markers included
			if (line.compare (pos, 9, "<![CDATA[") == 0)
			{
				auto found = line.find ("]]>", (size_t) pos + 9);
				auto closed = found != std::string::npos;
				auto end = closed ? (int) found + 3 : length;

				flush_range (ranges, State::CData, pos, end, false, !closed);
				pos = end;

				if (!closed)
				{
					state = State::CData;
					break;
				}

				continue;
			}

			// The text content and the opening bracket keep the default color
			if (line[pos] == '<')
			{
				state = State::Tag;
			}

			pos++;
			continue;
		}

		if (state == State::Tag)
		{
			auto c = line[pos];

			// The closing bracket keeps the default color and ends the tag
			if (c == '>')
			{
				pos++;
				state = State::Text;
				continue;
			}

			// A quote opens an attribute value; the value range covers both
			// quotes
			if (c == '"' || c == '\'')
			{
				auto value_state = c == '"' ? State::DoubleQuotedValue : State::SingleQuotedValue;
				auto start = pos;
				auto found = line.find (c, (size_t) pos + 1);
				auto closed = found != std::string::npos;
				auto end = closed ? (int) found + 1 : length;

				flush_range (ranges, value_state, start, end, false, !closed);
				pos = end;

				if (!closed)
				{
					state = value_state;
					break;
				}

				continue;
			}

			// A tag name or an attribute name
			if (is_name_char (c))
			{
				auto start = pos;

				while (pos < length && is_name_char (line[pos]))
				{
					pos++;
				}

				flush_range (ranges, State::Tag, start, pos, false);
				continue;
			}

			// The markup punctuation keeps the default color
			pos++;
			continue;
		}

		// Only a construct continued from the previous line reaches this
		// point: it runs to its own closing marker or to the end of the line
		const char *closing = state == State::Comment
			? "-->"
			: state == State::CData ? "]]>" : nullptr;

		if (closing != nullptr)
		{
			auto construct = state;
			auto found = line.find (closing, (size_t) pos);
			auto closed = found != std::string::npos;
			auto end = closed ? (int) found + (int) std::char_traits<char>::length (closing) : length;

			flush_range (ranges, construct, 0, end, true, !closed);
			pos = end;

			// A closed comment or CDATA section returns to the text
			state = closed ? State::Text : construct;
			continue;
		}

		// A continued attribute value ends at the quote that opened it
		auto quote = state == State::DoubleQuotedValue ? '"' : '\'';
		auto found = line.find (quote, (size_t) pos);
		auto closed = found != std::string::npos;
		auto end = closed ? (int) found + 1 : length;

		flush_range (ranges, state, 0, end, true, !closed);
		pos = end;

		if (!closed)
		{
			break;
		}

		// The rest of the tag follows the closed value
		state = State::Tag;
	}

	// Leave the final state for the next line in a zero-length range, so the
	// continuation does not depend on the text the line happens to end with
	ColorRange carrier;
	carrier.start = length;
	carrier.length = 0;
	carrier.type = type_for_state (state);
	carrier.color = color_for_state (state);
	carrier.continues_to_next = true;
	ranges.push_back (carrier);

	return ranges;
}

} // namespace Wenv::Apps::Colorizers
