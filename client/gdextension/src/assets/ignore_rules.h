#pragma once

#include <string>
#include <vector>

namespace yhde {

// The rules of one .gitignore file (https://git-scm.com/docs/gitignore):
// comments, negation with !, a trailing / for folders only, patterns with a
// / anchored to the file's own folder, and the wildcards * ? [...] and **.
// Paths are relative to the folder the .gitignore is in, with / separators.
class IgnoreRules {
public:
	void parse(const std::string &text);
	bool empty() const { return rules_.empty(); }
	// 1 = ignored, -1 = included again by a ! rule, 0 = no rule matches.
	int verdict(const std::string &rel, bool is_dir) const;

	static bool glob(const std::string &pattern, const std::string &text);

private:
	struct Rule {
		std::string pattern;
		bool negate = false;
		bool dir_only = false;
		bool anchored = false;
	};
	std::vector<Rule> rules_;
};

} // namespace yhde
