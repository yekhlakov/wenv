#pragma once

#include <string>
#include <vector>
#include "../Colorizer.h"

namespace Wenv::Apps::Colorizers
{

// A simple JSON colorizer. It recognizes strings, keywords, numbers and
// punctuation/whitespace. The state is carried between the lines only when a
// range continues onto the next line (an unterminated string or the default
// state)
class JsonColorizer : public Colorizer
{
public:
	enum class State
	{
		Default,
		String,
		Keyword,
		Number
	};

	std::vector<ColorRange> colorize (const std::string &line, const ColorRange *previous_range) override;

private:
	// Flush the current token/range into the result
	static void flush_range (std::vector<ColorRange> &ranges, State state, int start, int end, bool continues_from_previous);
};

} // namespace Wenv::Apps::Colorizers
