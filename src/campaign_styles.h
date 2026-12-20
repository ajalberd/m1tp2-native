#pragma once
namespace m1::campaign_ui {
enum Style { NightOps, Atlas, Terminal, FieldMap, NightMap, ReliefMap, StyleCount };
inline constexpr const char* styleNames[StyleCount] = {"A  Night ops", "B  Atlas",     "C  Terminal",
                                                       "D  Field map", "E  Night map", "F  Relief"};
} // namespace m1::campaign_ui
