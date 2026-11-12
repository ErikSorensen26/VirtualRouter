/**
 * @file ExecutorUtils.cpp
 * @brief The one registry walk that cannot live in the header it belongs to.
 */

#include "cli/execution/ExecutorUtils.hpp"

#include "cli/session/TreeNavigator.hpp"

namespace cli::execution::utils
{

bool collapsePendingField(cli::Context& ctx, uint8_t field)
{
    ctx.pendingCtxField = Context::NO_FIELD;
    bool ok = false;
    auto fn = [&]<typename Visited>(Visited&& accessor)
    {
        using V = std::remove_cvref_t<Visited>;
        if constexpr (requires { typename V::Field; })
        {
            using Field = typename V::Field;
            if constexpr (config::IsOwnedListField<Field>)
            {
                using Key = typename Field::key;
                static_assert(std::is_default_constructible_v<Key>,
                              "a field left pending must have a default-constructible key");
                auto* moved = accessor.emplaceBack(Key{}, config::NO_COMMAND_INDEX);
                if (!moved) return;

                ctx.rescope(static_cast<void*>(moved),
                    TreeNavigator::registryIdOf<std::remove_reference_t<decltype(*moved)>>());
                ok = true;
            }
        }
    };

    config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
    {
        using ENUM = typename Entry::type;
        if (config::registryIdV<ENUM> == ctx.ctxRegistry)
            visitOne<ENUM>(ctx, field, fn);
    });

    return ok;
}
}
