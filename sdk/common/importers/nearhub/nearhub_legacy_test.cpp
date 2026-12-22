#include "nearhub_legacy.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#if !defined(_WIN32)
#include <unistd.h>
#endif
using J = nlohmann::json;
using namespace canvas::sdk::nearhub;
namespace {
void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
J row(std::string id, int time, bool eraser, int y) {
    return {{"status", 1},
            {"data",
             {{"id", id},
              {"name", "displayLine"},
              {"x", 0},
              {"y", y},
              {"createTime", time},
              {"isEraser", eraser},
              {"lineWidth", 2},
              {"lineColor", R"({"placeIndex":0})"},
              {"points", J::array({{{"x", 0}, {"y", 0}}, {{"x", 80}, {"y", 0}}})}}}};
}
J shape(std::string id, int x) {
    return {{"status", 1},
            {"data",
             {{"id", id},
              {"name", "displayGraphics"},
              {"x", x},
              {"y", 10},
              {"width", 100},
              {"height", 40},
              {"item", {{"id", 0}}},
              {"bgColor", R"({"placeIndex":11})"},
              {"lineColor", R"({"placeIndex":0})"}}}};
}
J link(std::string id, J a, J b) {
    return {{"status", 1},
            {"data",
             {{"id", id},
              {"name", "displayLink"},
              {"from", a},
              {"to", b},
              {"linkStyle", 1},
              {"lineColor", R"({"placeIndex":0})"},
              {"arrowStyle", J::array({"none", "triangle"})}}}};
}
Plan parse(J rows) {
    return planPage(J{{"version", 1}, {"rows", std::move(rows)}}.dump());
}
bool rejected(J rows) {
    try {
        (void)parse(std::move(rows));
        return false;
    } catch (const std::invalid_argument&) {
        return true;
    }
}
} // namespace
int main() {
    try {
        auto a = shape("a", 20), b = shape("b", 200);
        auto linked = link("link",
                           {{"target", "a"}, {"direction", "InRectPosition.rightCenter"}},
                           {{"target", "b"}, {"direction", "InRectPosition.leftCenter"}});
        auto missing = link("missing",
                            {{"target", "none"}, {"direction", "InRectPosition.none"}},
                            {{"target", "none"}, {"direction", "InRectPosition.none"}});
        linked["data"]["text"] = "label";
        linked["data"]["fontColor"] = R"({"placeIndex":0})";
        linked["data"]["fontSize"] = 18;
        auto p = parse(J::array({a, b, linked, missing}));
        require(p.elements.size() == 3 && p.skipped.size() == 1, "shape/link count");
        require(p.elements[2].kind == Kind::connector && p.elements[2].start.x == 120 &&
                    p.elements[2].end.x == 200,
                "bound endpoints");
        require(p.skipped[0].reason == "missing-free-endpoint", "missing endpoint report");
        const J commands = J::parse(encodeCommands(p, std::string(32, 'a')));
        bool labelPreserved = false;
        for (const auto& step : commands.at("steps"))
            if (step.at("method") == "text.replace" && step.at("args").at("text") == "label")
                labelPreserved = true;
        require(labelPreserved, "connector label preserved");
        Plan straightRuns;
        Element pathElement; pathElement.sourceId = "path"; pathElement.kind = Kind::stroke;
        pathElement.points = {{0,0},{1,0},{2,0},{1,0},{1,1},{1,1}};
        pathElement.stroke.enabled = true; straightRuns.elements.push_back(pathElement);
        const auto simplified = J::parse(encodeCommands(straightRuns, ""));
        bool roundedCap = false, preservedReversal = false;
        for (const auto& step : simplified.at("steps")) {
            if (step.at("method") == "appearance.defaults" && step.at("args").value("strokeCap", 0) == 2)
                roundedCap = true;
            if (step.at("method") == "vector") {
                const auto& path = step.at("args").at("commands");
                preservedReversal = path.size() == 4 && path[1].at("point") == J::array({2,0}) &&
                    path[2].at("point") == J::array({1,0}) && path[3].at("point") == J::array({1,1});
            }
        }
        require(roundedCap && preservedReversal, "collinear compaction changed a pen reversal or round cap");
        // Legacy draws all shape bodies before the separate text layer and
        // finally its pencil layer, irrespective of interleaved source zIndex.
        Plan overlapping;
        Element caption; caption.sourceId = "caption"; caption.kind = Kind::rectangle;
        caption.width = 100; caption.height = 50; caption.text = "caption";
        caption.fontSize = 18; caption.fill.enabled = true;
        Element note = caption; note.sourceId = "note"; note.kind = Kind::sticky;
        note.text.clear();
        Element ink; ink.sourceId = "ink"; ink.kind = Kind::stroke;
        ink.points = {{0, 0}, {10, 10}}; ink.stroke.enabled = true;
        Element caption2 = caption; caption2.sourceId = "caption2"; caption2.text = "caption2";
        Element ink2 = ink; ink2.sourceId = "ink2"; ink2.x = 20;
        overlapping.elements = {ink, caption, note, caption2, ink2};
        const auto layers = J::parse(encodeCommands(overlapping, "")).at("steps");
        std::size_t noteIndex = layers.size(), textIndex = layers.size(), inkIndex = layers.size();
        std::vector<std::string> textOrder;
        std::vector<double> inkOrder;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            const auto method = layers[i].at("method");
            if (method == "sticky") noteIndex = i;
            if (method == "text.create" && textIndex == layers.size()) textIndex = i;
            if (method == "text.replace") textOrder.push_back(layers[i].at("args").at("text"));
            if (method == "vector") {
                if (inkIndex == layers.size()) inkIndex = i;
                inkOrder.push_back(layers[i].at("args").at("x"));
            }
        }
        require(noteIndex < textIndex && textIndex < inkIndex, "legacy separate text and ink layers");
        require(textOrder == std::vector<std::string>{"caption", "caption2"}, "text layer order");
        require(inkOrder == std::vector<double>{0, 20}, "ink layer order");
        bool widthSet = false;
        for (const auto& step : commands.at("steps"))
            if (step.at("method") == "text.width" && step.at("args").at("width").get<double>() > 0)
                widthSet = true;
        require(widthSet, "text creation explicitly sets the source width");
        linked["data"]["zIndex"] = -1;
        const auto layered = J::parse(encodeCommands(parse(J::array({a, b, linked})), ""));
        std::size_t firstConnector = layered.at("steps").size();
        std::size_t firstShape = layered.at("steps").size();
        for (std::size_t i = 0; i < layered.at("steps").size(); ++i) {
            const auto& method = layered.at("steps")[i].at("method");
            if (method == "connector" && firstConnector == layered.at("steps").size())
                firstConnector = i;
            if (method == "shape" && firstShape == layered.at("steps").size())
                firstShape = i;
        }
        require(firstShape < firstConnector, "bound connector follows its targets");
        const auto& connectorStep = layered.at("steps")[firstConnector].at("args");
        require(connectorStep.at("start").at("sourceTarget") == "a" &&
                    connectorStep.at("start").at("port") == 2 &&
                    connectorStep.at("end").at("sourceTarget") == "b" &&
                    connectorStep.at("end").at("port") == 4,
                "bound source identities and ports preserved");
        auto outline = shape("outline", 5);
        outline["data"]["bgColor"] = R"({"placeIndex":-1})";
        const auto outlineCommands = J::parse(encodeCommands(parse(J::array({outline})), ""));
        bool vectorPresent = false;
        for (const auto& step : outlineCommands.at("steps"))
            if (step.at("method") == "shape")
                vectorPresent = true;
        require(vectorPresent, "transparent shape with visible outline must render");

        p = parse(J::array({row("old", 1, false, 0),
                            row("eraser", 2, true, 0),
                            row("later", 3, false, 0),
                            row("far", 1, false, 100)}));
        require(p.elements.size() == 2 && p.skipped.size() == 2,
                "whole-stroke eraser and chronology");
        require(rejected(J::array({row("eraser", 2, true, 0), row("old", 2, false, 0)})),
                "tied erase must reject");
        const auto batch = [](J rows) { return J{{"version", 1}, {"rows", rows}}.dump(); };
        IncrementalScan scan;
        scan.append(batch(J::array({row("old", 1, false, 0), row("far", 1, false, 100)})));
        scan.append(batch(J::array({row("eraser", 2, true, 0)})));
        scan.append(batch(J::array({row("later", 3, false, 0)})));
        const auto scanned = scan.finish();
        require(scanned.rows == 4 && scanned.strokes == 3 && scanned.erasers == 1 &&
                    scanned.erasedIds == std::vector<std::string>{"old"},
                "cross-batch whole-stroke erase");
        bool poisoned = false;
        try { scan.append(batch(J::array({row("extra", 4, false, 0)}))); }
        catch (const std::invalid_argument&) { poisoned = true; }
        require(poisoned, "finished scan accepted append");
        for (bool eraserFirst : {false, true}) {
            IncrementalScan tie;
            const auto a = row("tie-a", 4, eraserFirst, 0);
            const auto b = row("tie-b", 4, !eraserFirst, 0);
            tie.append(batch(J::array({a})));
            bool rejectedTie = false;
            try { tie.append(batch(J::array({b}))); }
            catch (const std::invalid_argument&) { rejectedTie = true; }
            require(rejectedTie, "cross-batch equal-time erase not rejected");
            bool failedFinish = false;
            try { (void)tie.finish(); } catch (const std::invalid_argument&) { failedFinish = true; }
            require(failedFinish, "failed scan was not poisoned");
        }
        // Preserve the one-shot eraser-work bound even when most rows are
        // erasers and no stroke geometry happens to intersect.
        IncrementalScan complexity;
        J tooManyErasers = J::array();
        for (int i = 0; i < 1001; ++i) tooManyErasers.push_back(row("eraser-limit-" + std::to_string(i), 1, true, 0));
        for (std::size_t base = 0; base < tooManyErasers.size(); base += 100) {
            J part = J::array();
            for (std::size_t j = base; j < std::min(base + 100, tooManyErasers.size()); ++j)
                part.push_back(tooManyErasers[j]);
            complexity.append(batch(std::move(part)));
        }
        bool complexityRejected = false;
        try { (void)complexity.finish(); } catch (const std::invalid_argument&) { complexityRejected = true; }
        require(complexityRejected && rejected(tooManyErasers), "eraser complexity parity");
        IncrementalScan backwards;
        backwards.append(batch(J::array({row("future", 3, false, 0)})));
        bool rejectedOrder = false;
        try { backwards.append(batch(J::array({row("past", 1, false, 0)}))); }
        catch (const std::invalid_argument&) { rejectedOrder = true; }
        require(rejectedOrder, "out-of-order stroke accepted");
        IncrementalScan references;
        references.append(batch(J::array({linked, missing})));
        references.append(batch(J::array({a, b})));
        require(references.finish().missingConnectors == 1,
                "forward cross-batch binding or missing endpoint");
        for (int pass = 0; pass < 4; ++pass) {
            references.beginReplay();
            references.verifyReplay(batch(J::array({linked})));
            references.verifyReplay(batch(J::array({missing, a, b})));
            references.finishReplay();
        }
        bool fifthReplayRejected = false;
        try { references.beginReplay(); } catch (const std::invalid_argument&) { fifthReplayRejected = true; }
        require(fifthReplayRejected, "fifth replay unexpectedly accepted");
        auto ordinalA = a, ordinalB = b;
        ordinalA["sourceOrdinal"] = "10"; ordinalB["sourceOrdinal"] = "2";
        IncrementalScan orderedTies;
        orderedTies.append(batch(J::array({ordinalA, ordinalB})));
        (void)orderedTies.finish(); orderedTies.beginReplay();
        orderedTies.verifyReplay(batch(J::array({ordinalB, ordinalA})));
        orderedTies.finishReplay();
        IncrementalScan badTies;
        badTies.append(batch(J::array({ordinalA, ordinalB})));
        (void)badTies.finish(); badTies.beginReplay();
        bool tieOrderRejected = false;
        try { badTies.verifyReplay(batch(J::array({ordinalA, ordinalB}))); }
        catch (const std::invalid_argument&) { tieOrderRejected = true; }
        require(tieOrderRejected, "same-z source order not enforced");
        IncrementalScan repeatedOrdinal;
        auto sameOrdinal = ordinalB; sameOrdinal["sourceOrdinal"] = "10";
        bool repeatedOrdinalRejected = false;
        try { repeatedOrdinal.append(batch(J::array({ordinalA, sameOrdinal}))); }
        catch (const std::invalid_argument&) { repeatedOrdinalRejected = true; }
        require(repeatedOrdinalRejected, "duplicate source ordinal accepted");
        IncrementalScan mixedOrdinal;
        bool mixedOrdinalRejected = false;
        try { mixedOrdinal.append(batch(J::array({ordinalA, b}))); }
        catch (const std::invalid_argument&) { mixedOrdinalRejected = true; }
        require(mixedOrdinalRejected, "mixed source ordinal modes accepted");
        // Four bounded passes must emit the same ordered native requests as
        // the one-shot planner, including cross-batch bindings and erasure.
        auto pa = a, pb = b, pc = linked;
        pa["data"]["zIndex"] = 1; pb["data"]["zIndex"] = 2; pc["data"]["zIndex"] = 3;
        pa["data"]["text"] = "caption"; pa["data"]["fontColor"] = R"({"placeIndex":0})";
        auto oldStroke = row("old-stroke", 1, false, 0); oldStroke["data"]["zIndex"] = 4;
        auto eraser = row("erase", 2, true, 0); eraser["data"]["zIndex"] = 5;
        auto newStroke = row("new-stroke", 3, false, 0); newStroke["data"]["zIndex"] = 6;
        const auto allRows = J::array({pa, pb, pc, oldStroke, eraser, newStroke});
        const auto expected = J::parse(encodeCommands(parse(allRows), "")).at("steps");
        IncrementalScan parity;
        parity.append(batch(J::array({pa, pb})));
        parity.append(batch(J::array({pc, oldStroke})));
        parity.append(batch(J::array({eraser, newStroke})));
        (void)parity.finish();
        J actualSteps = J::array();
        std::vector<Skip> actualSkips;
        for (const auto phase : {EmitPhase::bodies, EmitPhase::connectors, EmitPhase::text, EmitPhase::ink}) {
            parity.beginReplay();
            for (const auto& chunk : {J::array({pa, pb}), J::array({pc, oldStroke}), J::array({eraser, newStroke})}) {
                auto part = parity.verifyReplay(batch(chunk));
                actualSkips.insert(actualSkips.end(), part.skipped.begin(), part.skipped.end());
                const auto steps = J::parse(encodeCommands(part, "", phase)).at("steps");
                for (const auto& step : steps) actualSteps.push_back(step);
            }
            parity.finishReplay();
        }
        require(actualSteps == expected, "bounded replay differs from one-shot commands");
        require(actualSkips.size() == 2 && actualSkips[0].reason == "erased-stroke" &&
                    actualSkips[1].reason == "eraser-applied", "bounded replay skip report");
        IncrementalScan changedReplay;
        changedReplay.append(batch(J::array({a, b})));
        (void)changedReplay.finish();
        changedReplay.beginReplay();
        auto changed = a; changed["data"]["x"] = 21;
        bool changedRejected = false;
        try { changedReplay.verifyReplay(batch(J::array({changed}))); }
        catch (const std::invalid_argument&) { changedRejected = true; }
        require(changedRejected, "mutated replay record accepted");
        IncrementalScan incompleteReplay;
        incompleteReplay.append(batch(J::array({a, b})));
        (void)incompleteReplay.finish();
        incompleteReplay.beginReplay();
        incompleteReplay.verifyReplay(batch(J::array({a})));
        bool incompleteRejected = false;
        try { incompleteReplay.finishReplay(); } catch (const std::invalid_argument&) { incompleteRejected = true; }
        require(incompleteRejected, "incomplete replay accepted");
        IncrementalScan duplicateReplay;
        duplicateReplay.append(batch(J::array({a, b})));
        (void)duplicateReplay.finish();
        duplicateReplay.beginReplay();
        duplicateReplay.verifyReplay(batch(J::array({a})));
        bool replayDuplicateRejected = false;
        try { duplicateReplay.verifyReplay(batch(J::array({a}))); }
        catch (const std::invalid_argument&) { replayDuplicateRejected = true; }
        require(replayDuplicateRejected, "duplicate replay accepted");
        auto firstZ = a, secondZ = b;
        firstZ["data"]["zIndex"] = 1; secondZ["data"]["zIndex"] = 2;
        IncrementalScan wrongZ;
        wrongZ.append(batch(J::array({firstZ, secondZ})));
        (void)wrongZ.finish();
        wrongZ.beginReplay();
        wrongZ.verifyReplay(batch(J::array({secondZ})));
        bool wrongZRejected = false;
        try { wrongZ.verifyReplay(batch(J::array({firstZ}))); }
        catch (const std::invalid_argument&) { wrongZRejected = true; }
        require(wrongZRejected, "out-of-order replay accepted");

        IncrementalScan unknownReference;
        unknownReference.append(batch(J::array({linked, a})));
        bool rejectedMissingTarget = false;
        try { (void)unknownReference.finish(); }
        catch (const std::invalid_argument&) { rejectedMissingTarget = true; }
        require(rejectedMissingTarget, "missing cross-batch target accepted");
        bool failedAfterMissingTarget = false;
        try { (void)unknownReference.finish(); }
        catch (const std::invalid_argument&) { failedAfterMissingTarget = true; }
        require(failedAfterMissingTarget, "failed link validation was not poisoned");
        auto badRoute = linked;
        badRoute["data"]["linkStyle"] = 99;
        IncrementalScan invalidStyle;
        invalidStyle.append(batch(J::array({badRoute, a, b})));
        bool rejectedStyle = false;
        try { (void)invalidStyle.finish(); }
        catch (const std::invalid_argument&) { rejectedStyle = true; }
        require(rejectedStyle, "invalid cross-batch connector style accepted");
        IncrementalScan nonShapeTarget;
        nonShapeTarget.append(batch(J::array({linked, row("a", 1, false, 0), b})));
        bool rejectedWrongTarget = false;
        try { (void)nonShapeTarget.finish(); }
        catch (const std::invalid_argument&) { rejectedWrongTarget = true; }
        require(rejectedWrongTarget, "cross-batch link to stroke accepted");
        IncrementalScan cancelledScan;
        cancelledScan.append(batch(J::array({a})));
        cancelledScan.cancel();
        bool rejectedAfterCancel = false;
        try { cancelledScan.append(batch(J::array({b}))); }
        catch (const std::invalid_argument&) { rejectedAfterCancel = true; }
        require(rejectedAfterCancel, "cancelled scan accepted append");
        IncrementalScan duplicate;
        duplicate.append(batch(J::array({shape("repeat", 1)})));
        bool rejectedDuplicate = false;
        try { duplicate.append(batch(J::array({shape("repeat", 2)}))); }
        catch (const std::invalid_argument&) { rejectedDuplicate = true; }
        require(rejectedDuplicate, "cross-batch duplicate accepted");
        IncrementalScan large;
        constexpr int largeCount = 100000;
        for (int base = 0; base < largeCount; base += 100) {
            J rows = J::array();
            for (int j = 0; j < 100; ++j) rows.push_back(shape("large-" + std::to_string(base+j), j));
            large.append(batch(std::move(rows)));
        }
        require(large.finish().rows == largeCount, "large multi-batch scan count");
        IncrementalScan oversized;
        J rows = J::array();
        for (int j = 0; j < 257; ++j) rows.push_back(shape("over-" + std::to_string(j), j));
        bool rejectedOversized = false;
        try { oversized.append(batch(std::move(rows))); }
        catch (const std::invalid_argument&) { rejectedOversized = true; }
        require(rejectedOversized, "oversized batch accepted");


        // Non-rewindable source: every row is supplied once, in original order,
        // including a forward binding and an eraser before its target in input
        // order. Timestamp ordering, later ink and paint layers remain internal.
        auto earlierInk = row("once-ink", 1, false, 0);
        auto eraseInk = row("once-erase", 2, true, 0);
        auto laterInk = row("once-later", 3, false, 0);
        const auto singleRows = J::array({linked, b, eraseInk, a, earlierInk, laterInk});
        const auto expectedSingle = J::parse(encodeCommands(parse(singleRows), ""));
        auto nonRewindable = singleRows;
        std::size_t sourceCursor = 0;
        const auto nextBatch = [&] {
            if (sourceCursor == nonRewindable.size()) throw std::runtime_error("source cannot rewind");
            auto source = std::move(nonRewindable[sourceCursor]);
            nonRewindable[sourceCursor++] = nullptr;
            return J{{"version", 1}, {"rows", J::array({std::move(source)})}}.dump();
        };
        SingleInput single;
        while (sourceCursor < nonRewindable.size()) single.append(nextBatch());
        bool rewindRejected = false;
        try { (void)nextBatch(); } catch (const std::runtime_error&) { rewindRejected = true; }
        require(rewindRejected, "source unexpectedly supports reread");
        require(single.rows() == singleRows.size() && single.inputBytes() > 0, "single input progress");
        const auto singlePlan = single.finish();
        require(J::parse(encodeCommands(singlePlan, "")) == expectedSingle,
                "single input changed bindings, erase order or paint layers");
        require(std::any_of(singlePlan.skipped.begin(), singlePlan.skipped.end(),
                            [](const auto& skip){return skip.sourceId == "once-ink" && skip.reason == "erased-stroke";}),
                "single input missed earlier erased stroke");
        require(std::any_of(singlePlan.elements.begin(), singlePlan.elements.end(),
                            [](const auto& element){return element.sourceId == "once-later";}),
                "single input erased later stroke");
#if !defined(__EMSCRIPTEN__)
        PagedInput paged;
        for (const auto& item : singleRows) paged.append(batch(J::array({item})));
        const auto pagedReport = paged.prepare();
        J pagedSteps = J::array();
        Plan chunk;
        EmitPhase emittedPhase = EmitPhase::all;
        while (paged.next(chunk, emittedPhase)) {
            require(chunk.elements.size() <= 32, "oversized planned chunk");
            const auto encoded = J::parse(encodeCommands(chunk, "", emittedPhase));
            for (const auto& step : encoded.at("steps")) pagedSteps.push_back(step);
        }
        require(pagedSteps == expectedSingle.at("steps"), "paged output changed paint ordering or bindings");
        auto actualReport = J::parse(encodeCommands(pagedReport, "")).at("report");
        actualReport["converted"] = paged.converted();
        require(actualReport == expectedSingle.at("report"), "paged report changed");
        {
            // Split inside every JSON token, escape and UTF-8 sequence; the
            // caller never has to rediscover row boundaries.
            J fragments = singleRows;
            fragments[3]["data"]["text"] = "中文\\\"quoted";
            fragments[3]["data"]["fontColor"] = R"({"placeIndex":0})";
            const auto source = batch(fragments);
            PagedInput fragmented, contiguous;
            fragmented.beginSource();
            for (std::size_t i = 0; i < source.size(); ++i)
                fragmented.appendSource(std::string_view(source.data() + i, 1));
            fragmented.endSource(); contiguous.append(source);
            const auto fReport = fragmented.prepare(), cReport = contiguous.prepare();
            require(fReport.skipped.size() == cReport.skipped.size() &&
                    fragmented.converted() == contiguous.converted(), "fragmented report changed");
            Plan f, c; EmitPhase fp = EmitPhase::all, cp = EmitPhase::all;
            while (fragmented.next(f, fp)) {
                require(contiguous.next(c, cp) && fp == cp && encodeCommands(f, "", fp) == encodeCommands(c, "", cp),
                        "fragmented source changed commands");
            }
            require(!contiguous.next(c, cp), "fragmented source ended early");
            PagedInput truncated;
            truncated.beginSource(); truncated.appendSource(R"({"version":1,"rows":[)" );
            bool rejectedTruncation = false;
            try { truncated.endSource(); } catch (const std::invalid_argument&) { rejectedTruncation = true; }
            require(rejectedTruncation, "truncated fragmented source accepted");
        }
        {
            J thousand = J::array();
            for (int j = 0; j < 1000; ++j) {
                auto item = shape("thousand-" + std::to_string(j), j);
                item["data"]["padding"] = std::string(300, 'p');
                thousand.push_back(std::move(item));
            }
            auto large = shape("large-record", 0);
            large["status"] = 0;
            large["data"]["padding"] = std::string(270000, 'p');
            thousand.push_back(std::move(large));
            const auto input = batch(thousand);
            require(input.size() > 262144, "large source fixture");
            PagedInput oneCall, smallCalls;
            oneCall.append(input);
            for (std::size_t i = 0; i < thousand.size(); i += 50) {
                J part = J::array();
                for (std::size_t j = i; j < std::min(i + 50, thousand.size()); ++j) part.push_back(thousand[j]);
                smallCalls.append(batch(std::move(part)));
            }
            auto firstReport = oneCall.prepare(), secondReport = smallCalls.prepare();
            require(oneCall.converted() == 1000 && oneCall.converted() == smallCalls.converted() &&
                        firstReport.skipped.size() == secondReport.skipped.size(), "large source report changed");
            const auto collect = [&](PagedInput& source) {
                J steps = J::array(); Plan c; EmitPhase p = EmitPhase::all;
                while (source.next(c, p)) {
                    const auto encoded = J::parse(encodeCommands(c, "", p));
                    for (const auto& step : encoded.at("steps")) steps.push_back(step);
                }
                return steps;
            };
            require(collect(oneCall) == collect(smallCalls), "large source changed output");
        }
        {
            PagedInput limited(256, 1800);
            auto largeItem = shape("quota-a", 0);
            largeItem["data"]["text"] = std::string(1000, 'a');
            largeItem["data"]["fontColor"] = R"({"placeIndex":0})";
            limited.append(batch(J::array({largeItem})));
            require(limited.spilled(), "small budget did not spill");
            largeItem["data"]["id"] = "quota-b";
            bool quotaRejected = false;
            try { limited.append(batch(J::array({largeItem}))); }
            catch (const std::invalid_argument& error) { quotaRejected = std::string(error.what()) == "STORAGE_QUOTA"; }
            require(quotaRejected, "storage quota not enforced");
            bool poisoned = false;
            try { (void)limited.prepare(); } catch (const std::invalid_argument&) { poisoned = true; }
            require(poisoned, "failed spool accepted retry without a new session");
        }
        {
            PagedInput cancelledPaged;
            cancelledPaged.append(batch(J::array({a})));
            (void)cancelledPaged.prepare();
            std::atomic_bool cancel{true};
            bool wasCancelled = false;
            try { (void)cancelledPaged.next(chunk, emittedPhase, &cancel); }
            catch (const std::invalid_argument& error) { wasCancelled = std::string(error.what()) == "CANCELLED"; }
            require(wasCancelled, "paged emission ignored cancellation");
        }
        {
            PagedInput escapedKeys;
            escapedKeys.append(R"({"\u0072ows":[],"\u0076ersion":1})");
            (void)escapedKeys.prepare();
            require(escapedKeys.converted() == 0, "escaped root keys or empty page rejected");
            PagedInput malformedPage;
            bool malformedRejected = false;
            try { malformedPage.append(R"({"version":1,"rows":[{"status":0,"data":{"id":"x"}},false]})"); }
            catch (const std::invalid_argument&) { malformedRejected = true; }
            require(malformedRejected, "invalid later row accepted");
            bool partialRejected = false;
            try { (void)malformedPage.prepare(); } catch (const std::invalid_argument&) { partialRejected = true; }
            require(partialRejected, "malformed envelope left a publishable prefix");
            PagedInput oversizedRecord;
            auto huge = shape("huge", 0);
            huge["data"]["padding"] = std::string(2 * 1024 * 1024, 'x');
            bool limitRejected = false;
            try { oversizedRecord.append(batch(J::array({huge}))); }
            catch (const std::invalid_argument& error) { limitRejected = std::string(error.what()) == "ROW_SIZE_LIMIT"; }
            require(limitRejected, "single record resource limit not enforced");
        }
#if !defined(_WIN32)
        {
            auto pattern = (std::filesystem::temp_directory_path() / "axiom-import-test-XXXXXX").string();
            std::vector<char> path(pattern.begin(), pattern.end()); path.push_back('\0');
            const auto* directory = mkdtemp(path.data());
            require(directory != nullptr, "test cache directory");
            const std::filesystem::path root(directory);
            {
                PagedInput withCache(256, 8192, root.string());
                auto item = shape("cached", 0);
                item["data"]["text"] = std::string(1000, 'x');
                item["data"]["fontColor"] = R"({"placeIndex":0})";
                withCache.append(batch(J::array({item})));
                require(withCache.spilled(), "private cache did not spill");
                require(std::filesystem::is_empty(root / "axiom-nearhub-import"),
                        "private cache retained a named payload");
            }
            require(std::filesystem::is_empty(root / "axiom-nearhub-import"), "private cache cleanup");
            std::filesystem::remove(root / "axiom-nearhub-import");
            std::filesystem::remove(root);
        }
#endif
        // More than the former whole-page limits, without ever presenting a
        // batch twice. Text makes the decoded payload exceed the RAM budget.
        PagedInput largePaged;
        constexpr int largePagedCount = 11000;
        const std::string longText(900, 'x');
        for (int base = 0; base < largePagedCount; base += 50) {
            J part = J::array();
            for (int j = 0; j < 50; ++j) {
                auto item = shape("paged-" + std::to_string(base + j), j);
                item["data"]["text"] = longText;
                item["data"]["fontColor"] = R"({"placeIndex":0})";
                part.push_back(std::move(item));
            }
            largePaged.append(batch(std::move(part)));
        }
        require(largePaged.rows() == largePagedCount && largePaged.inputBytes() > 8388608 &&
                    largePaged.spilled(), "large source did not use private spill");
        (void)largePaged.prepare();
        std::size_t bodies = 0, texts = 0;
        while (largePaged.next(chunk, emittedPhase)) {
            require(chunk.elements.size() <= 32, "large plan exceeded chunk limit");
            if (emittedPhase == EmitPhase::bodies) bodies += chunk.elements.size();
            if (emittedPhase == EmitPhase::text) texts += chunk.elements.size();
        }
        require(largePaged.converted() == largePagedCount && bodies == largePagedCount &&
                    texts == largePagedCount, "large plan lost records");
#endif
        SingleInput cancelledSingle;
        cancelledSingle.append(J{{"version", 1}, {"rows", J::array({a})}}.dump());
        cancelledSingle.cancel();
        bool cancelledRejected = false;
        try { (void)cancelledSingle.finish(); } catch (const std::invalid_argument&) { cancelledRejected = true; }
        require(cancelledRejected, "cancelled single input accepted finish");

        require(rejected(J::array({a, a})), "duplicate identity must reject");
        auto bad = shape("bad", 0);
        bad["data"]["item"]["id"] = 99;
        require(rejected(J::array({bad})), "unsupported shape must reject");
        auto invalidStatus = shape("badstatus", 0);
        invalidStatus["status"] = 4294967297ULL;
        require(rejected(J::array({invalidStatus})), "oversized status must reject");
        auto missingTarget = linked;
        missingTarget["data"]["from"]["target"] = "foreign";
        require(rejected(J::array({a, b, missingTarget})), "foreign target must reject");
        auto noColor = shape("nocolor", 0);
        noColor["data"].erase("bgColor");
        require(rejected(J::array({noColor})), "missing color must reject");
        bool depthRejected = false;
        try {
            (void)planPage(std::string(65, '[') + "0" + std::string(65, ']'));
        } catch (const std::invalid_argument&) {
            depthRejected = true;
        }
        require(depthRejected, "excessive nesting must reject");
        bool duplicateRejected = false;
        try {
            (void)planPage(R"({"version":1,"version":1,"rows":[]})");
        } catch (const std::invalid_argument&) {
            duplicateRejected = true;
        }
        require(duplicateRejected, "duplicate JSON key must reject");
        auto duplicateColor = shape("duplicate-color", 0);
        duplicateColor["data"]["bgColor"] = R"({"placeIndex":0,"placeIndex":1})";
        require(rejected(J::array({duplicateColor})), "duplicate color key must reject");
        auto deepColor = shape("deep-color", 0);
        deepColor["data"]["bgColor"] = std::string(65, '[') + "0" + std::string(65, ']');
        require(rejected(J::array({deepColor})), "deep nested color must reject");

        std::cout << "nearhub planner tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
