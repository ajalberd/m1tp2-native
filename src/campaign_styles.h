#pragma once
namespace m1::campaign_ui {
enum Style { NightOps, Atlas, Terminal, FieldMap, NightMap, ReliefMap, Classic1998, StyleCount };
inline constexpr const char* styleNames[StyleCount] = {"A  Night ops", "B  Atlas",     "C  Terminal",
                                                       "D  Field map", "E  Night map", "F  Relief",
                                                       "G  Classic 98"};
} // namespace m1::campaign_ui
