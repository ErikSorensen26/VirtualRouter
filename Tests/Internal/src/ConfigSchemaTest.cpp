// ConfigSchemaTest.cpp

#include <gtest/gtest.h>

#include "registry/schema/EnumSchema.hpp"
#include "registry/config/ConfigFieldResolver.hpp"
#include "registry/schema/TupleSchema.hpp"
#include "registry/config/global/VrfRegistry.h"
#include "registry/config/policy/RouteMapRegistry.h"
#include "registry/config/router/BgpRegistry.h"
#include "registry/config/router/EigrpRegistry.h"
#include "registry/config/router/OspfRegistry.h"

namespace
{

TEST(Internal_ConfigSchemaTest, EnumMemberIndexIsTheEnumValue)
{
    static_assert(std::is_enum_v<config::OspfAreaType>);

    static_assert(schema::findEnumMember<config::OspfAreaType>(utils::tokenHash("NORMAL")) == 0);
    static_assert(schema::findEnumMember<config::OspfAreaType>(utils::tokenHash("STUB")) == 1);
    static_assert(schema::findEnumMember<config::OspfAreaType>(utils::tokenHash("NSSA")) == 2);

    static_assert(static_cast<std::size_t>(config::OspfAreaType::NORMAL) == 0);
    static_assert(static_cast<std::size_t>(config::OspfAreaType::NSSA) == 2);

    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, EnumCountIsNotAMember)
{
    static_assert(schema::EnumTable<config::OspfAreaType>::count == 3);
    static_assert(schema::findEnumMember<config::OspfAreaType>(utils::tokenHash("COUNT")) == schema::ENUM_NOT_FOUND);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, UnknownEnumMemberDoesNotResolve)
{
    static_assert(schema::findEnumMember<config::OspfAreaType>(utils::tokenHash("")) == schema::ENUM_NOT_FOUND);
    static_assert(schema::findEnumMember<config::OspfAreaType>(utils::tokenHash("stub")) == schema::ENUM_NOT_FOUND);
    static_assert(schema::findEnumMember<config::OspfAreaType>(utils::tokenHash("TOTALLY_STUB")) == schema::ENUM_NOT_FOUND);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, EnumCarriesItsTypeName)
{
    static_assert(schema::EnumTableOf<config::OspfAreaType>::typeHash == utils::tokenHash("OspfAreaType"));
    static_assert(schema::EnumTableOf<config::OspfAreaType>::typeName == "OspfAreaType");
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, EnumNamesAreForDiagnosticsOnly)
{
    static_assert(schema::enumMemberName<config::OspfAreaType>(1) == "STUB");
    static_assert(schema::enumMemberName<config::OspfAreaType>(2) == "NSSA");

    static_assert(schema::enumMemberName<config::OspfAreaType>(3).empty());
    static_assert(schema::enumMemberName<config::OspfAreaType>(0xFFFF).empty());
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, UnregisteredTypeHasNoEnumTable)
{
    static_assert(!std::is_enum_v<int>);
    static_assert(!std::is_enum_v<config::OspfAreaType*>);
    static_assert(schema::findEnumMember<int>(utils::tokenHash("NORMAL")) == schema::ENUM_NOT_FOUND);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, TupleMemberIndexIsThePosition)
{
    static_assert(schema::TupleInfo<config::OspfAreaRange>::count == 3);

    static_assert(schema::TupleInfo<config::OspfAreaRange>::members[0] == utils::tokenHash("prefix"));
    static_assert(schema::TupleInfo<config::OspfAreaRange>::members[1] == utils::tokenHash("notAdvertise"));
    static_assert(schema::TupleInfo<config::OspfAreaRange>::members[2] == utils::tokenHash("cost"));

    static_assert(schema::TupleInfo<config::OspfAreaRange>::names[0] == "prefix");
    static_assert(schema::TupleInfo<config::OspfAreaRange>::names[2] == "cost");
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, TupleTablesAreParallelToTheTuple)
{
    static_assert(schema::TupleInfo<config::OspfAreaRange>::members.size() == schema::TupleInfo<config::OspfAreaRange>::count);
    static_assert(schema::TupleInfo<config::OspfAreaRange>::names.size() == schema::TupleInfo<config::OspfAreaRange>::count);
    static_assert(schema::tup::sizeV<config::OspfAreaRange> == schema::TupleInfo<config::OspfAreaRange>::count);

    static_assert(std::is_same_v<
        schema::tup::ElementAt<config::OspfAreaRange, 1>, bool>);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, TupleAccessorMatchesTheNamedIndex)
{
    config::OspfAreaRange t{};

    t.notAdvertise = true;
    t.cost = 42u;

    EXPECT_TRUE(schema::tup::get<1>(t));
    ASSERT_TRUE(schema::tup::get<2>(t).has_value());
    EXPECT_EQ(*schema::tup::get<2>(t), 42u);

    EXPECT_TRUE(t.notAdvertise);
    EXPECT_EQ(*t.cost, 42u);
}

TEST(Internal_ConfigSchemaTest, TupleTypeDoesNotIdentifyASchema)
{
    static_assert(!std::is_same_v<config::OspfTrafEngInterface, config::PolicyRouteMapMetricRange>);

    static_assert(schema::TupleInfo<config::OspfTrafEngInterface>::members[0] != schema::TupleInfo<config::PolicyRouteMapMetricRange>::members[0]);
    SUCCEED();
}

template <typename Reg, auto M>
using SchemaAt = config::SchemaOf<typename Reg::template FieldType<M>>;

TEST(Internal_ConfigSchemaTest, FieldsSharingATupleTypeKeepSeparateSchemas)
{
    static_assert(std::is_same_v<
        SchemaAt<config::RouteMapSequenceRegistry, &config::RouteMapSequenceRegistry::MATCH_METRIC>,
        config::PolicyRouteMapMetricRange>);

    // Named against the route-map schema, so its own members resolve...
    static_assert(schema::findTupleMember<
        SchemaAt<config::RouteMapSequenceRegistry, &config::RouteMapSequenceRegistry::MATCH_METRIC>>(
            utils::tokenHash("deviation")) == 1);

    // ...and the OSPF schema's members, which share the tuple type, do not.
    static_assert(schema::findTupleMember<
        SchemaAt<config::RouteMapSequenceRegistry, &config::RouteMapSequenceRegistry::MATCH_METRIC>>(
            utils::tokenHash("interfaceId")) == schema::TUPLE_NOT_FOUND);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, TwoFieldsMayShareOneSchema)
{
    static_assert(std::is_same_v<
        SchemaAt<config::RouteMapSequenceRegistry, &config::RouteMapSequenceRegistry::MATCH_METRIC>,
        SchemaAt<config::RouteMapSequenceRegistry, &config::RouteMapSequenceRegistry::MATCH_EXTERNAL_METRIC>>);

    static_assert(schema::findTupleMember<
        SchemaAt<config::RouteMapSequenceRegistry, &config::RouteMapSequenceRegistry::MATCH_EXTERNAL_METRIC>>(
            utils::tokenHash("metric")) == 0);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, LiveFieldsResolveTheirMembers)
{
    static_assert(schema::hasTupleSchemaV<SchemaAt<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>>);
    static_assert(schema::findTupleMember<SchemaAt<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>>(
        utils::tokenHash("cost")) == 2);
    static_assert(schema::TupleInfo<SchemaAt<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>>::names[0] == "prefix");

    static_assert(schema::hasTupleSchemaV<SchemaAt<config::EigrpRegistry, &config::EigrpRegistry::ADMIN_DISTANCE_RANGES>>);
    static_assert(schema::hasTupleSchemaV<SchemaAt<config::BgpRegistry, &config::BgpRegistry::BGP_LISTEN_RANGE>>);
    static_assert(schema::hasTupleSchemaV<SchemaAt<config::VrfRegistry, &config::VrfRegistry::ARP_STATIC_ENTRY>>);

    static_assert(std::is_same_v<
        SchemaAt<config::OspfAreaRegistry, &config::OspfAreaRegistry::RANGE>, config::OspfAreaRange>);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, FieldWithoutSchemaReportsAbsent)
{
    static_assert(!schema::hasTupleSchemaV<SchemaAt<config::OspfRegistry, &config::OspfRegistry::ROUTER_ID>>);
    static_assert(schema::findTupleMember<SchemaAt<config::OspfRegistry, &config::OspfRegistry::ROUTER_ID>>(utils::tokenHash("prefix"))
                  == schema::TUPLE_NOT_FOUND);
    SUCCEED();
}
}
