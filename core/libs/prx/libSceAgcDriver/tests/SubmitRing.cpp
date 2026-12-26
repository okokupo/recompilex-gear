#include "prx/libSceAgcDriver/Graphics/include/SubmitRing.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

int failures = 0;

void Require(bool condition, const std::string& what) {
    if (condition) return;
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", what.c_str());
}

std::string Printed(const char* reason, bool expected = true) {
    std::FILE* file = std::tmpfile();
    Require(file != nullptr, "the test could open a temporary file");
    if (file == nullptr) return {};
    const bool wrote = AgcDriver::SubmitRing::Print(reason, file);
    std::rewind(file);
    std::string text;
    char buffer[4096];
    while (const std::size_t size = std::fread(buffer, 1, sizeof(buffer), file)) text.append(buffer, size);
    std::fclose(file);
    Require(wrote == expected, std::string("Print wrote the ring: ") + (wrote ? "yes" : "no"));
    return text;
}

std::size_t LineIndex(const std::string& text, std::string_view part) { return text.find(part); }

bool HasLine(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

void OrderCase() {
    AgcDriver::SubmitRing::ResetForTest();
    const auto batch = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 7), "batch=1:7 guest=1 draws=3 disp=0");
    const auto frame = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Present, 5, "frame=5 img=2 clear=0 scaled=1");
    Require(batch == 1 && frame == 2, "two records took the sequence numbers 1 and 2");
    AgcDriver::SubmitRing::MarkDone(batch);
    const std::string text = Printed("device lost reported");
    const std::string header = "[gpu] submit-ring: device lost reported; the last 2 of 2 vkQueueSubmit, newest first";
    Require(HasLine(text, header), "the header names the reason and the counts: " + text);
    const auto batchLine = LineIndex(text, "[gpu] submit-ring #1 recorder age=");
    const auto frameLine = LineIndex(text, "[gpu] submit-ring #2 present age=");
    Require(batchLine != std::string::npos && frameLine != std::string::npos, "both entries are printed");
    Require(frameLine < batchLine, "the newest entry comes first");
    Require(HasLine(text, " done=0 frame=5 img=2 clear=0 scaled=1"), "the pending presentation shows its summary and done=0");
    Require(HasLine(text, " done=1 batch=1:7 guest=1 draws=3 disp=0"), "the completed batch shows its summary and done=1");
    Require(HasLine(text, " age="), "every entry shows its age");
    Require(std::count(text.begin(), text.end(), '\n') == 3, "the header and the two entries, nothing else");
    const std::string again = Printed("device lost hook", false);
    Require(again.empty(), "a second report prints nothing");
}

void WrapCase() {
    AgcDriver::SubmitRing::ResetForTest();
    constexpr std::uint64_t extra = 2;
    for (std::uint64_t number = 1; number <= AgcDriver::SubmitRing::Capacity + extra; ++number) {
        AgcDriver::SubmitRing::Record(number % 2 == 0 ? AgcDriver::SubmitRing::Tag::Present : AgcDriver::SubmitRing::Tag::Resource, number, "item=%llu", static_cast<unsigned long long>(number));
    }
    Require(AgcDriver::SubmitRing::RecordedForTest() == AgcDriver::SubmitRing::Capacity + extra, "every submission was recorded");
    const std::string text = Printed("device lost reported");
    std::istringstream lines(text);
    std::string line;
    std::uint64_t expected = AgcDriver::SubmitRing::Capacity + extra;
    std::size_t entries = 0;
    std::size_t header = 0;
    while (std::getline(lines, line)) {
        if (line.rfind("[gpu] submit-ring: ", 0) == 0) {
            ++header;
            Require(line.find("the last 64 of 66 vkQueueSubmit") != std::string::npos, "the header keeps the totals: " + line);
            continue;
        }
        constexpr std::string_view prefix = "[gpu] submit-ring #";
        if (line.rfind(prefix, 0) != 0) continue;
        ++entries;
        const auto number = std::strtoull(line.c_str() + prefix.size(), nullptr, 10);
        Require(number == expected, "the entries run from the newest (#66) down by one: " + line);
        Require(line.find(" item=" + std::to_string(number) + " ") != std::string::npos || line.ends_with(" item=" + std::to_string(number)), "entry #" + std::to_string(number) + " carries its own summary: " + line);
        expected = number == 0 ? 0 : number - 1;
    }
    Require(header == 1, "one header line");
    Require(entries == AgcDriver::SubmitRing::Capacity, "only the newest 64 entries are kept");
    Require(HasLine(text, "[gpu] submit-ring #66 present age=") && HasLine(text, " item=66"), "the newest entry is #66");
    Require(HasLine(text, "[gpu] submit-ring #3 resource age=") && HasLine(text, " item=3"), "the oldest kept entry is #3");
    Require(!HasLine(text, "submit-ring #2 ") && !HasLine(text, "submit-ring #1 ") && !HasLine(text, "item=2\n") && !HasLine(text, "item=1\n"), "entries #1 and #2 are gone");
}

void ThroughCase() {
    AgcDriver::SubmitRing::ResetForTest();
    AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1");
    AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 2), "batch=1:2");
    AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 3), "batch=1:3");
    AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(2, 1), "batch=2:1");
    const auto present = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Present, 9, "frame=9");
    AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::MetalfxCompose, 0, "metalfx compose");
    AgcDriver::SubmitRing::MarkDoneThrough(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 2));
    AgcDriver::SubmitRing::MarkDone(present + 100);
    AgcDriver::SubmitRing::MarkDone(0);
    const std::string text = Printed("device lost reported");
    Require(HasLine(text, " done=1 batch=1:1") && HasLine(text, " done=1 batch=1:2"), "batches 1 and 2 of recorder 1 completed");
    Require(HasLine(text, " done=0 batch=1:3"), "batch 3 of recorder 1 is still pending");
    Require(HasLine(text, " done=0 batch=2:1"), "recorder 2's batch is not touched by recorder 1's completion");
    Require(HasLine(text, " done=0 frame=9"), "another tag is not touched by the recorder's completion");
    Require(HasLine(text, " done=? metalfx compose"), "a site that cannot observe its completion shows done=?");
}

void ResultCase() {
    AgcDriver::SubmitRing::ResetForTest();
    const auto failed = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 4), "batch=1:4 draws=2");
    AgcDriver::SubmitRing::NoteResult(failed, -4);
    AgcDriver::SubmitRing::NoteResult(failed + 7, -4);
    const std::string text = Printed("device lost reported");
    Require(HasLine(text, " done=0 batch=1:4 draws=2 vkQueueSubmit=-4"), "the failed submission carries its Vulkan result");
}

}

int main(int argc, char** argv) {
    const std::string_view choice = argc > 1 ? argv[1] : "order";
    if (choice == "off") {
#if defined(_WIN32)
        _putenv_s("APS5_NO_SUBMIT_RING", "1");
#else
        ::setenv("APS5_NO_SUBMIT_RING", "1", 1);
#endif
        AgcDriver::SubmitRing::ResetForTest();
        const auto seq = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, 1, "batch=1");
        Require(seq == 0, "a switched-off ring records nothing");
        Require(AgcDriver::SubmitRing::RecordedForTest() == 0, "no entry was stored");
        AgcDriver::SubmitRing::MarkDone(1);
        AgcDriver::SubmitRing::MarkDoneThrough(AgcDriver::SubmitRing::Tag::Recorder, 1);
        std::FILE* file = std::tmpfile();
        Require(file != nullptr, "the test could open a temporary file");
        if (file != nullptr) {
            Require(!AgcDriver::SubmitRing::Print("device lost reported", file), "a switched-off ring does not print");
            std::rewind(file);
            char buffer[256];
            const std::size_t size = std::fread(buffer, 1, sizeof(buffer), file);
            Require(size == 0, "nothing was written");
            std::fclose(file);
        }
    } else if (choice == "wrap") {
        WrapCase();
    } else if (choice == "through") {
        ThroughCase();
    } else if (choice == "result") {
        ResultCase();
    } else if (choice == "order") {
        OrderCase();
        WrapCase();
        ThroughCase();
        ResultCase();
    } else {
        std::fprintf(stderr, "usage: %s [order|wrap|through|result|off]\n", argv[0]);
        return 2;
    }
    if (failures != 0) {
        std::fprintf(stderr, "RESULT FAIL submit-ring case=%*.s failures=%d\n", static_cast<int>(choice.size()), choice.data(), failures);
        return 1;
    }
    std::printf("RESULT PASS submit-ring case=%*.s\n", static_cast<int>(choice.size()), choice.data());
    return 0;
}
