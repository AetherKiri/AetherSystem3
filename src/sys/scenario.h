#ifndef _SCENARIO_H_
#define _SCENARIO_H_

#include <string>
#include <utility>
#include <vector>
#include <stdint.h>
#include "dri.h"
#include "common.h"

class Encoding;

class Scenario {
public:
	void open(const char* file_name);
	bool loaded() const { return adisk.loaded(); }
	void page_jump(int page, int addr);
	int default_addr() {
        if (data_size_ < 2) sys_error("Scenario header is truncated");
        return data_[0] | data_[1] << 8;
    }

	int page() const { return page_; }
	// start address of the current command
	int cmd_addr() const { return cmd_addr_; }
	// current address, possibly in the middle of a command
	int current_addr() const { return addr_; }

	void jump_to(int addr) { cmd_addr_ = addr_ = addr; }
	void skip(int n) { addr_ += n; }

	uint8_t fetch_command();
	void update_cmd_addr() { cmd_addr_ = addr_; }

	bool eof() const { return !data_ || addr_ < 0 || static_cast<size_t>(addr_) >= data_size_; }
	uint8_t getd() {
        if (addr_ < 0 || static_cast<size_t>(addr_) >= data_size_)
            sys_error("Scenario read beyond page %d at %04x", page_, addr_);
        return data_[addr_++];
    }
	uint16_t getw() {
		uint16_t w = getd();
		w |= getd() << 8;
		return w;
	}
	void ungetd() { addr_--; }
	void skip_syseng_string(Encoding *enc, uint8_t terminator);
	int safe_mblen(Encoding *enc, uint8_t first_byte) const;
	std::string get_syseng_string(Encoding *enc, uint8_t terminator);
	std::string get_string_operand(Encoding *enc);

	void label_call(int label);
	size_t label_stack_size() const;
	void label_stack_pop();
	void label_stack_clear();

	void page_call(int page);
	size_t page_stack_size() const;
	void page_stack_pop();
	void page_stack_clear();

	[[noreturn]] void unknown_command(uint8_t cmd);

	struct StackFrame {
		bool is_page_call;
		uint8_t page;
		uint16_t addr;

		StackFrame(bool is_page_call, uint8_t page, uint16_t addr)
			: is_page_call(is_page_call), page(page), addr(addr) {}
	};
	const std::vector<StackFrame>& get_call_stack() const { return call_stack; }
	void set_call_stack(std::vector<StackFrame> frames) { call_stack = std::move(frames); }
	int write_instruction(int page, int addr, uint8_t op);

private:
	std::vector<uint8_t>* load_page(int page);

	Dri adisk;
	std::vector<std::vector<uint8_t>> pages_;
	std::vector<uint8_t> old_page_;
	const uint8_t* data_ = nullptr;
	size_t data_size_ = 0;
	int page_ = 0;
	int addr_ = 0;
	int cmd_addr_ = 0;
	std::vector<StackFrame> call_stack;
};

#endif // _SCENARIO_H_
