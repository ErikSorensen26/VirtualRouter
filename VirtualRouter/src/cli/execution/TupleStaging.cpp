/**
 * @file TupleStaging.cpp
 * @brief The one tuple commit that has to instantiate the registry field fan-out.
 */

#include "cli/execution/TupleStaging.hpp"

#include "cli/execution/ExecutorUtils.hpp"

namespace cli::execution
{

bool commitOneTuple(cli::Context& ctx, std::span<Token*> members)
{
    // Every member in the span shares a field, so any of them identifies it.
    const tree::CommandNode probe{ .regId = members[0]->effectiveRegId() };
    const uint32_t provenance = deepestMember(members)->node.nodeIndex();

    bool ok = false;
    utils::visitBound(ctx, probe, [&](auto&& accessor)
    {
        using Visited = std::remove_cvref_t<decltype(accessor)>;

        if constexpr (requires { typename Visited::Field; })
        {
            using Field = typename Visited::Field;

            if constexpr (config::IsListField<Field>)
            {
                using Node = typename Field::element;

                if constexpr (utils::IsTuple<Node>::value)
                {
                    Node staging{};
                    if (fillTuple(ctx, staging, members))
                        ok = utils::setListEntry(accessor, ctx, staging, provenance);
                }
            }
            else if constexpr (config::IsValueField<Field>)
            {
                using Node = typename Field::type;

                if constexpr (utils::IsTuple<Node>::value)
                {
                    Node staging = accessor.hasValue() ? accessor.load() : Node{};
                    if (fillTuple(ctx, staging, members))
                        ok = utils::setValueEntry(accessor, ctx, staging, provenance);
                }
            }
        }
    });

    return ok;
}
}
