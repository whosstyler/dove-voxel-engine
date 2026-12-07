#pragma once
#include <string>
#include <vector>

// What the quest log screen ("quests", key J) needs from a quest system. A system named "QuestSystem" that also
// derives from IQuestLog is picked up automatically (GameContext::FindSystem + dynamic_cast); without one the
// screen shows "No quests yet".
struct QuestView
{
    std::string title;
    std::string description;
    std::string giver;    // NPC / board that gave the quest
    std::string progress; // e.g. "Catch 3 fish (1/3)", may contain '\n'
    bool done = false;
    std::string reward;   // optional, e.g. "120 coins"
};

class IQuestLog
{
public:
    virtual ~IQuestLog() = default;
    // Appends the active quests and the completed ones (done = true).
    virtual void GetQuests(std::vector<QuestView>& out) const = 0;
};
