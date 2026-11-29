#include "restoration/window_matcher.h"

#include <QHash>
#include <QSet>

#include <algorithm>
#include <functional>
#include <queue>
#include <utility>

namespace kwm::restoration
{
namespace
{

bool identityMatches(const profiles::WindowMatch &expected, const RuntimeWindow &runtime)
{
    switch (expected.applicationIdentity.kind)
    {
    case profiles::ApplicationIdentityKind::DesktopFileName:
        if (runtime.desktopFileName != expected.applicationIdentity.value)
        {
            return false;
        }
        break;
    case profiles::ApplicationIdentityKind::ResourceClass:
        if (runtime.resourceClass != expected.applicationIdentity.value)
        {
            return false;
        }
        break;
    }

    if (expected.role.has_value() && runtime.role != expected.role)
    {
        return false;
    }
    return true;
}

struct Component
{
    QVector<int> expected;
    QVector<int> runtime;
};

struct Matching
{
    QHash<int, int> expectedToRuntime;
    int cardinality = 0;
};

Matching maximumMatching(const QVector<int> &expectedIndices, const QVector<QVector<int>> &edges,
                         int bannedExpected = -1, int bannedRuntime = -1)
{
    QHash<int, int> runtimeToExpected;
    const QSet<int> allowedRuntime([&expectedIndices, &edges]() {
        QSet<int> values;
        for (const int expectedIndex : expectedIndices)
        {
            for (const int runtimeIndex : edges.at(expectedIndex))
            {
                values.insert(runtimeIndex);
            }
        }
        return values;
    }());

    std::function<bool(int, QSet<int> &)> augment = [&](int expectedIndex, QSet<int> &visitedRuntime) {
        for (const int runtimeIndex : edges.at(expectedIndex))
        {
            if (!allowedRuntime.contains(runtimeIndex) || visitedRuntime.contains(runtimeIndex) ||
                (expectedIndex == bannedExpected && runtimeIndex == bannedRuntime))
            {
                continue;
            }
            visitedRuntime.insert(runtimeIndex);
            const auto current = runtimeToExpected.constFind(runtimeIndex);
            if (current == runtimeToExpected.cend())
            {
                runtimeToExpected.insert(runtimeIndex, expectedIndex);
                return true;
            }
            const int displacedExpected = current.value();
            if (augment(displacedExpected, visitedRuntime))
            {
                runtimeToExpected.insert(runtimeIndex, expectedIndex);
                return true;
            }
        }
        return false;
    };

    Matching result;
    for (const int expectedIndex : expectedIndices)
    {
        QSet<int> visitedRuntime;
        if (augment(expectedIndex, visitedRuntime))
        {
            ++result.cardinality;
        }
    }
    for (auto it = runtimeToExpected.cbegin(); it != runtimeToExpected.cend(); ++it)
    {
        result.expectedToRuntime.insert(it.value(), it.key());
    }
    return result;
}

QVector<Component> connectedComponents(const QVector<QVector<int>> &edges,
                                        const QVector<QVector<int>> &reverseEdges)
{
    QVector<Component> components;
    QSet<int> visitedExpected;
    QSet<int> visitedRuntime;

    for (qsizetype start = 0; start < edges.size(); ++start)
    {
        if (visitedExpected.contains(static_cast<int>(start)) || edges.at(start).isEmpty())
        {
            continue;
        }

        Component component;
        std::queue<std::pair<bool, int>> pending;
        pending.push({true, static_cast<int>(start)});
        visitedExpected.insert(static_cast<int>(start));

        while (!pending.empty())
        {
            const auto [isExpected, index] = pending.front();
            pending.pop();
            if (isExpected)
            {
                component.expected.push_back(index);
                for (const int runtimeIndex : edges.at(index))
                {
                    if (!visitedRuntime.contains(runtimeIndex))
                    {
                        visitedRuntime.insert(runtimeIndex);
                        pending.push({false, runtimeIndex});
                    }
                }
            }
            else
            {
                component.runtime.push_back(index);
                for (const int expectedIndex : reverseEdges.at(index))
                {
                    if (!visitedExpected.contains(expectedIndex))
                    {
                        visitedExpected.insert(expectedIndex);
                        pending.push({true, expectedIndex});
                    }
                }
            }
        }
        std::sort(component.expected.begin(), component.expected.end());
        std::sort(component.runtime.begin(), component.runtime.end());
        components.push_back(std::move(component));
    }
    return components;
}

} // namespace

QVector<WindowMatchDecision> WindowMatcher::match(const QVector<ExpectedWindow> &expected,
                                                 const QVector<RuntimeWindow> &runtimeWindows)
{
    QVector<QVector<int>> edges(expected.size());
    QVector<QVector<int>> reverseEdges(runtimeWindows.size());
    QVector<WindowMatchDecision> decisions;
    decisions.reserve(expected.size());

    for (qsizetype expectedIndex = 0; expectedIndex < expected.size(); ++expectedIndex)
    {
        const ExpectedWindow &expectedWindow = expected.at(expectedIndex);
        for (qsizetype runtimeIndex = 0; runtimeIndex < runtimeWindows.size(); ++runtimeIndex)
        {
            if (!identityMatches(expectedWindow.window.match, runtimeWindows.at(runtimeIndex)))
            {
                continue;
            }
            edges[expectedIndex].push_back(static_cast<int>(runtimeIndex));
            reverseEdges[runtimeIndex].push_back(static_cast<int>(expectedIndex));
        }
        decisions.push_back({expectedWindow.applicationId, expectedWindow.window.id,
                             edges.at(expectedIndex).isEmpty() ? WindowMatchStatus::Missing : WindowMatchStatus::Ambiguous,
                             std::nullopt, {}});
    }

    const QVector<Component> components = connectedComponents(edges, reverseEdges);
    for (const Component &component : components)
    {
        const Matching matching = maximumMatching(component.expected, edges);
        bool unique = true;
        for (auto it = matching.expectedToRuntime.cbegin(); it != matching.expectedToRuntime.cend(); ++it)
        {
            const Matching alternative = maximumMatching(component.expected, edges, it.key(), it.value());
            if (alternative.cardinality == matching.cardinality)
            {
                unique = false;
                break;
            }
        }

        if (!unique)
        {
            for (const int expectedIndex : component.expected)
            {
                WindowMatchDecision &decision = decisions[expectedIndex];
                decision.status = WindowMatchStatus::Ambiguous;
                for (const int runtimeIndex : edges.at(expectedIndex))
                {
                    decision.candidateRuntimeWindowIds.push_back(runtimeWindows.at(runtimeIndex).id);
                }
            }
            continue;
        }

        for (const int expectedIndex : component.expected)
        {
            WindowMatchDecision &decision = decisions[expectedIndex];
            const auto runtimeIndex = matching.expectedToRuntime.constFind(expectedIndex);
            if (runtimeIndex == matching.expectedToRuntime.cend())
            {
                decision.status = WindowMatchStatus::Missing;
                for (const int candidateIndex : edges.at(expectedIndex))
                {
                    decision.candidateRuntimeWindowIds.push_back(runtimeWindows.at(candidateIndex).id);
                }
                continue;
            }
            decision.status = WindowMatchStatus::Matched;
            decision.runtimeWindowId = runtimeWindows.at(runtimeIndex.value()).id;
        }
    }

    return decisions;
}

} // namespace kwm::restoration
