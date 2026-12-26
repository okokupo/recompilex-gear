#include "prx/libSceAgcDriver/Graphics/include/SubmitRing.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>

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

// The number after `field=` on the line that has `part`, or -2 when the line or the field is missing.
long long FieldOn(const std::string& text, std::string_view part, std::string_view field) {
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.find(part) == std::string::npos) continue;
        const auto at = line.find(std::string(field) + "=");
        if (at == std::string::npos) return -2;
        return std::strtoll(line.c_str() + at + field.size() + 1, nullptr, 10);
    }
    return -2;
}

char HowOn(const std::string& text, std::string_view part) {
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.find(part) == std::string::npos) continue;
        const auto at = line.find("how=");
        if (at == std::string::npos) return '!';
        return line[at + 4];
    }
    return '!';
}

void OrderCase() {
    AgcDriver::SubmitRing::ResetForTest();
    const auto batch = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 7), "batch=1:7 guest=1 draws=3 disp=0");
    const auto frame = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Present, 5, "frame=5 img=2 clear=0 scaled=1");
    Require(batch == 1 && frame == 2, "two records took the sequence numbers 1 and 2");
    AgcDriver::SubmitRing::MarkDone(batch, AgcDriver::SubmitRing::How::Fence);
    const std::string text = Printed("device lost reported");
    const std::string header = "[gpu] submit-ring: device lost reported; the last 2 of 2 vkQueueSubmit, newest first";
    Require(HasLine(text, header), "the header names the reason and the counts: " + text);
    Require(HasLine(text, " sinceLost=-1 "), "without a reported loss the header says sinceLost=-1: " + text);
    const auto batchLine = LineIndex(text, "[gpu] submit-ring #1 recorder age=");
    const auto frameLine = LineIndex(text, "[gpu] submit-ring #2 present age=");
    Require(batchLine != std::string::npos && frameLine != std::string::npos, "both entries are printed");
    Require(frameLine < batchLine, "the newest entry comes first");
    Require(HasLine(text, " done=0 wait=0 doneAge=- how=- frame=5 img=2 clear=0 scaled=1"), "the pending presentation shows wait=0, no doneAge, no how and done=0");
    Require(HasLine(text, " done=1 wait=0 doneAge="), "the completed batch shows done=1 and a doneAge");
    Require(FieldOn(text, "submit-ring #1 recorder", "doneAge") >= 0, "doneAge of a completed batch is a non-negative number of microseconds");
    Require(HasLine(text, " how=f batch=1:7 guest=1 draws=3 disp=0"), "the completed batch shows how=f (marked by its fence site) and its summary");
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
    AgcDriver::SubmitRing::MarkDone(present + 100, AgcDriver::SubmitRing::How::Fence);
    AgcDriver::SubmitRing::MarkDone(0, AgcDriver::SubmitRing::How::Fence);
    const std::string text = Printed("device lost reported");
    Require(HasLine(text, " done=1 wait=0 doneAge="), "the batches completed show a doneAge");
    Require(HasLine(text, " how=t batch=1:1") && HasLine(text, " how=t batch=1:2"), "batches 1 and 2 of recorder 1 completed, both flushed by the later completion (how=t)");
    Require(HasLine(text, " done=0 wait=0 doneAge=- how=- batch=1:3"), "batch 3 of recorder 1 is still pending");
    Require(HasLine(text, " done=0 wait=0 doneAge=- how=- batch=2:1"), "recorder 2's batch is not touched by recorder 1's completion");
    Require(HasLine(text, " done=0 wait=0 doneAge=- how=- frame=9"), "another tag is not touched by the recorder's completion");
    Require(HasLine(text, " done=? wait=0 doneAge=- how=- metalfx compose"), "a site that cannot observe its completion shows done=?");
}

void ResultCase() {
    AgcDriver::SubmitRing::ResetForTest();
    const auto failed = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 4), "batch=1:4 draws=2");
    AgcDriver::SubmitRing::NoteResult(failed, -4);
    AgcDriver::SubmitRing::NoteResult(failed + 7, -4);
    const std::string text = Printed("device lost reported");
    Require(HasLine(text, " done=0 wait=0 doneAge=- how=- batch=1:4 draws=2 vkQueueSubmit=-4"), "the failed submission carries its Vulkan result");
}

void WaitingCase() {
    AgcDriver::SubmitRing::ResetForTest();
    const auto first = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1");
    const auto second = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 2), "batch=1:2");
    const auto other = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Resource, 0, "resource batch kept=0");
    AgcDriver::SubmitRing::SetWaiting(second, true);
    AgcDriver::SubmitRing::SetWaiting(second + 50, true);
    std::string text;
    std::FILE* file = std::tmpfile();
    Require(file != nullptr, "the test could open a temporary file");
    Require(AgcDriver::SubmitRing::Print("device lost reported", file), "the ring prints while a wait is in progress");
    std::rewind(file);
    char buffer[4096];
    while (const std::size_t size = std::fread(buffer, 1, sizeof(buffer), file)) text.append(buffer, size);
    std::fclose(file);
    Require(HasLine(text, " done=0 wait=1 doneAge=- how=- batch=1:2"), "a batch whose finish(wait) has not returned shows wait=1: " + text);
    Require(HasLine(text, " done=0 wait=0 doneAge=- how=- batch=1:1"), "a batch nobody waits for shows wait=0");
    Require(HasLine(text, " done=0 wait=0 doneAge=- how=- resource batch kept=0"), "another tag is not touched by the wait flag");
    Require(other != 0 && first != 0, "the resource entry and the first batch were recorded");
    AgcDriver::SubmitRing::ResetForTest();
    const auto again = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 3), "batch=1:3");
    AgcDriver::SubmitRing::SetWaiting(again, true);
    AgcDriver::SubmitRing::SetWaiting(again, false);
    text = Printed("device lost reported");
    Require(HasLine(text, " done=0 wait=0 doneAge=- how=- batch=1:3"), "a wait that ended clears wait");
    AgcDriver::SubmitRing::ResetForTest();
    const auto last = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 4), "batch=1:4");
    AgcDriver::SubmitRing::SetWaiting(last, true);
    AgcDriver::SubmitRing::MarkDone(last, AgcDriver::SubmitRing::How::Wait);
    text = Printed("device lost reported");
    Require(HasLine(text, " done=1 wait=0 doneAge=") && HasLine(text, " how=w batch=1:4"), "a completed batch never shows wait=1 and shows how=w when its own wait returned");
}

void DoneAgeCase() {
    AgcDriver::SubmitRing::ResetForTest();
    const auto early = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1");
    AgcDriver::SubmitRing::MarkDone(early, AgcDriver::SubmitRing::How::Timeline);
    const auto before = AgcDriver::SubmitRing::NowUs();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto late = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 2), "batch=1:2");
    AgcDriver::SubmitRing::MarkDone(late, AgcDriver::SubmitRing::How::QueueIdle);
    const auto slept = AgcDriver::SubmitRing::NowUs() - before;
    const std::string text = Printed("device lost reported");
    const auto earlyAge = FieldOn(text, "submit-ring #1 recorder", "doneAge");
    const auto lateAge = FieldOn(text, "submit-ring #2 recorder", "doneAge");
    Require(earlyAge >= slept && earlyAge < slept + 5'000'000, "the earlier completion has the larger doneAge (" + std::to_string(earlyAge) + " vs slept " + std::to_string(slept) + ")");
    Require(lateAge >= 0 && lateAge <= earlyAge, "the later completion has the smaller doneAge (" + std::to_string(lateAge) + ")");
    Require(HowOn(text, "submit-ring #1 recorder") == 'r' && HowOn(text, "submit-ring #2 recorder") == 'q', "how names who observed each completion: r for a timeline read, q for vkQueueWaitIdle");
    Require(FieldOn(text, "submit-ring #2 recorder", "doneAge") >= 0 && !HasLine(text, "doneAge=- how=r") && !HasLine(text, "doneAge=- how=q"), "a completed entry never shows doneAge=- with a how");
}

void FourDispatchCase() {
    AgcDriver::SubmitRing::ResetForTest();
    const AgcDriver::SubmitRing::Dispatch dispatches[5] = {
        {1, 1, 1, 0x1000, 0xa000, false}, {256, 1, 1, 0x1000, 0xa000, false}, {4, 1, 1, 0x2000, 0xb000, false}, {8, 8, 2, 0x3000, 0xc000, true}, {16, 1, 1, 0x4000, 0xd000, false},
    };
    const auto batch = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1 disp=5");
    AgcDriver::SubmitRing::NoteDispatches(batch, dispatches);
    AgcDriver::SubmitRing::NoteDispatches(batch + 9, dispatches);
    const auto plain = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 2), "batch=1:2 disp=0");
    const auto next = AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 3), "batch=1:3 disp=1");
    const AgcDriver::SubmitRing::Dispatch again[1] = {{1, 1, 1, 0x3000, 0xc000, false}};
    AgcDriver::SubmitRing::NoteDispatches(next, again);
    std::uint64_t programs[16] = {};
    const auto count = AgcDriver::SubmitRing::ProgramsForHang(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::hours(1)).count(), programs, 16);
    Require(count == 3, "three distinct programs are named, newest first, each once: " + std::to_string(count));
    Require(count == 3 && programs[0] == 0x3000 && programs[1] == 0x1000 && programs[2] == 0x2000, "the newest batch's program comes first, then the four kept of the first batch (the fifth is past the four slots): " + std::to_string(count));
    Require(AgcDriver::SubmitRing::ProgramsForHang(0, programs, 16) == 0, "a zero window names no program");
    Require(AgcDriver::SubmitRing::ProgramsForHang(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::hours(1)).count(), programs, 2) == 2, "the cap holds");
    Require(AgcDriver::SubmitRing::ProgramsForHang(1, nullptr, 16) == 0 && AgcDriver::SubmitRing::ProgramsForHang(1, programs, 0) == 0, "no output, no programs");
    Require(plain != 0, "the batch without dispatches was recorded");
    const std::string text = Printed("device lost reported");
    Require(HasLine(text, " done=0 wait=0 doneAge=- how=- batch=1:1 disp=5"), "the dispatch notes do not change the summary");
}

void LostCase() {
    AgcDriver::SubmitRing::ResetForTest();
    AgcDriver::SubmitRing::Record(AgcDriver::SubmitRing::Tag::Recorder, AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1");
    const auto before = AgcDriver::SubmitRing::NowUs();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    AgcDriver::SubmitRing::NoteLost();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    AgcDriver::SubmitRing::NoteLost();
    const auto sinceLost = FieldOn(Printed("device lost reported"), "[gpu] submit-ring:", "sinceLost");
    Require(sinceLost >= 20'000 && sinceLost < 5'000'000, "sinceLost counts from the first NoteLost: " + std::to_string(sinceLost));
    Require(AgcDriver::SubmitRing::NowUs() - before >= 40'000, "the test slept past both notes");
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
        AgcDriver::SubmitRing::MarkDone(1, AgcDriver::SubmitRing::How::Fence);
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
    } else if (choice == "waiting") {
        WaitingCase();
    } else if (choice == "doneage") {
        DoneAgeCase();
    } else if (choice == "four") {
        FourDispatchCase();
    } else if (choice == "lost") {
        LostCase();
    } else if (choice == "order") {
        OrderCase();
        WrapCase();
        ThroughCase();
        ResultCase();
        WaitingCase();
        DoneAgeCase();
        FourDispatchCase();
        LostCase();
    } else {
        std::fprintf(stderr, "usage: %s [order|wrap|through|result|waiting|doneage|four|lost|off]\n", argv[0]);
        return 2;
    }
    if (failures != 0) {
        std::fprintf(stderr, "RESULT FAIL submit-ring case=%*.s failures=%d\n", static_cast<int>(choice.size()), choice.data(), failures);
        return 1;
    }
    std::printf("RESULT PASS submit-ring case=%*.s\n", static_cast<int>(choice.size()), choice.data());
    return 0;
}
