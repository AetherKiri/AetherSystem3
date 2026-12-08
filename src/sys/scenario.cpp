#include "scenario.h"
#include <algorithm>
#include <string.h>
#include "common.h"
#include "encoding.h"

uint8_t Scenario::fetch_command()
{
	if (addr_ < 2 || static_cast<size_t>(addr_) >= data_size_)
		sys_error("Scenario error: invalid address %d:%04x", page_, addr_);

	// Skip SysEng's "new style" marker
	if (page_ == 0 && addr_ == 2 && data_size_ >= 5 && data_[2] == 'R' && data_[3] == 'E' && data_[4] == 'V')
		addr_ = 5;

	update_cmd_addr();
	return getd();
}

std::vector<uint8_t>* Scenario::load_page(int page)
{
	if (static_cast<size_t>(page) < pages_.size() && !pages_[page].empty())
		return &pages_[page];
	std::vector<uint8_t> data = adisk.load(page + 1);
	if (data.empty())
		return nullptr;
	if (static_cast<size_t>(page) >= pages_.size())
		pages_.resize(page + 1);
	pages_[page] = std::move(data);
	return &pages_[page];
}

void Scenario::open(const char* file_name)
{
	if (data_ && page_ >= 0 && static_cast<size_t>(page_) < pages_.size() &&
	    data_ == pages_[page_].data()) {
		old_page_ = std::move(pages_[page_]);
		data_ = old_page_.data();
		data_size_ = old_page_.size();
	}
	pages_.clear();
	adisk.open(file_name);
}

void Scenario::page_jump(int page, int addr)
{
	std::vector<uint8_t>* page_data = load_page(page);
	old_page_.clear();
	if (page_data) {
		data_ = page_data->data();
		data_size_ = page_data->size();
	} else {
		data_ = nullptr;
		data_size_ = 0;
	}
	page_ = page;
	cmd_addr_ = addr_ = addr;
}

int Scenario::safe_mblen(Encoding *enc, uint8_t first_byte) const
{
	int len = enc->mblen(first_byte);
	if (len <= 1)
		return 1;
	if (!data_ || addr_ < 0 || static_cast<size_t>(addr_) >= data_size_)
		return 1;
	size_t rem = data_size_ - static_cast<size_t>(addr_);
	if (enc->mblen(0xc2) == 2) {
		// UTF-8 mode: only consume multi-byte sequences with valid lead and continuation bytes
		// so untranslated Shift-JIS text in partially translated scripts never eats terminators/opcodes.
		if (first_byte < 0xc2 || first_byte > 0xf4 || rem < static_cast<size_t>(len - 1))
			return 1;
		for (int j = 0; j < len - 1; ++j) {
			if ((data_[addr_ + j] & 0xc0) != 0x80)
				return 1;
		}
		return len;
	}
	// Shift-JIS mode: require a valid SJIS trail byte so stray UTF-8/CP1252 bytes never eat '\'' / '"' / ':'.
	uint8_t trail = data_[addr_];
	if (trail < 0x40 || trail == 0x7f || trail > 0xfc)
		return 1;
	return 2;
}

void Scenario::skip_syseng_string(Encoding *enc, uint8_t terminator)
{
	for (;;) {
		uint8_t c = getd();
		if (c == terminator)
			break;
		if (c == '\\')
			c = getd();
		int len = safe_mblen(enc, c);
		for (int j = 1; j < len; ++j)
			(void)getd();
	}
}

std::string Scenario::get_syseng_string(Encoding *enc, uint8_t terminator)
{
	std::string out;
	for (;;) {
		uint8_t c = getd();
		if (c == terminator)
			break;
		if (c == '\\')
			c = getd();
		int len = safe_mblen(enc, c);
		out.push_back(static_cast<char>(c));
		for (int j = 1; j < len; ++j)
			out.push_back(static_cast<char>(getd()));
	}
	return out;
}

std::string Scenario::get_string_operand(Encoding *enc)
{
	uint8_t c = getd();
	if (c == '\'' || c == '"')
		return get_syseng_string(enc, c);
	std::string value;
	for (; c != ':'; c = getd())
		value.push_back(static_cast<char>(c));
	return value;
}

void Scenario::label_call(int label)
{
	if (label == 0) {
		// Return
		auto it = std::find_if(call_stack.rbegin(), call_stack.rend(),
			[](const StackFrame& frame) { return !frame.is_page_call; });
		if (it == call_stack.rend()) {
			WARNING("Label stack underflow");
			return;
		}
		if (it != call_stack.rbegin()) {
			WARNING("Return from non-top label call");
		}
		if (it->page != page_) {
			sys_error("Illegal label return at %d:%04x", page_, cmd_addr_);
		}
		jump_to(it->addr);
		call_stack.erase(std::next(it).base());
	} else {
		call_stack.emplace_back(false, page_, addr_);
		jump_to(label);
	}
}

size_t Scenario::label_stack_size() const
{
	return std::count_if(call_stack.begin(), call_stack.end(),
		[](const StackFrame& frame) { return !frame.is_page_call; });
}

void Scenario::label_stack_pop()
{
	auto it = std::find_if(call_stack.rbegin(), call_stack.rend(),
		[](const StackFrame& frame) { return !frame.is_page_call; });
	if (it == call_stack.rend())
		return;
	call_stack.erase(std::next(it).base());
}

void Scenario::label_stack_clear()
{
	call_stack.erase(std::remove_if(call_stack.begin(), call_stack.end(),
		[](const StackFrame& frame) { return !frame.is_page_call; }), call_stack.end());
}

void Scenario::page_call(int target_page)
{
	if (target_page == 0) {
		// Return
		auto it = std::find_if(call_stack.rbegin(), call_stack.rend(),
			[](const StackFrame& frame) { return frame.is_page_call; });
		if (it == call_stack.rend()) {
			WARNING("Page stack underflow");
			return;
		}
		if (it != call_stack.rbegin()) {
			WARNING("Return from non-top page call");
		}
		page_jump(it->page, it->addr);
		call_stack.erase(std::next(it).base());
	} else {
		call_stack.emplace_back(true, page_, addr_);
		page_jump(target_page, 2);
	}
}

size_t Scenario::page_stack_size() const
{
	return std::count_if(call_stack.begin(), call_stack.end(),
		[](const StackFrame& frame) { return frame.is_page_call; });
}

void Scenario::page_stack_pop()
{
	auto it = std::find_if(call_stack.rbegin(), call_stack.rend(),
		[](const StackFrame& frame) { return frame.is_page_call; });
	if (it == call_stack.rend())
		return;
	call_stack.erase(std::next(it).base());
}

void Scenario::page_stack_clear()
{
	call_stack.erase(std::remove_if(call_stack.begin(), call_stack.end(),
		[](const StackFrame& frame) { return frame.is_page_call; }), call_stack.end());
}

[[noreturn]] void Scenario::unknown_command(uint8_t cmd)
{
	if (cmd >= 0x20 && cmd < 0x7f) {
		sys_error("Unknown Command: '%c' at %d:%04x", cmd, page_, cmd_addr_);
	} else {
		sys_error("Unknown Command: %02x at %d:%04x", cmd, page_, cmd_addr_);
	}
}

int Scenario::write_instruction(int page, int addr, uint8_t op)
{
	std::vector<uint8_t>* page_data = load_page(page);
	if (!page_data)
		return -1;
	if (addr < 0 || addr >= static_cast<int>(page_data->size()))
		return -1;
	uint8_t old_op = (*page_data)[addr];
	(*page_data)[addr] = op;
	return old_op;
}
