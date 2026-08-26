// ConfigSchemaTest.cpp

#include <gtest/gtest.h>

#include "registry/EnumSchema.hpp"
#include "registry/config/ConfigTable.hpp"
#include "registry/TupleSchema.hpp"
#include "registry/components/global/VrfRegistry.h"
#include "registry/components/policy/RouteMapRegistry.h"
#include "registry/components/router/BgpRegistry.h"
#include "registry/components/router/EigrpRegistry.h"
#include "registry/components/router/OspfRegistry.h"

namespace
{

TEST(Internal_ConfigSchemaTest, EnumMemberIndexIsTheEnumValue)
{
    static_assert(registry::hasEnumSchemaV<config::OspfAreaType>);

    static_assert(registry::findEnumMember<config::OspfAreaType>(registry::tokenHash("NORMAL")) == 0);
    static_assert(registry::findEnumMember<config::OspfAreaType>(registry::tokenHash("STUB")) == 1);
    static_assert(registry::findEnumMember<config::OspfAreaType>(registry::tokenHash("NSSA")) == 2);

    static_assert(static_cast<std::size_t>(config::OspfAreaType::NORMAL) == 0);
    static_assert(static_cast<std::size_t>(config::OspfAreaType::NSSA) == 2);

    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, EnumCountIsNotAMember)
{
    static_assert(registry::enumMemberCount<config::OspfAreaType>() == 3);
    static_assert(registry::findEnumMember<config::OspfAreaType>(registry::tokenHash("COUNT")) == registry::ENUM_NOT_FOUND);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, UnknownEnumMemberDoesNotResolve)
{
    static_assert(registry::findEnumMember<config::OspfAreaType>(registry::tokenHash("")) == registry::ENUM_NOT_FOUND);
    static_assert(registry::findEnumMember<config::OspfAreaType>(registry::tokenHash("stub")) == registry::ENUM_NOT_FOUND);
    static_assert(registry::findEnumMember<config::OspfAreaType>(registry::tokenHash("TOTALLY_STUB")) == registry::ENUM_NOT_FOUND);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, EnumCarriesItsTypeName)
{
    static_assert(registry::EnumTableOf<config::OspfAreaType>::typeHash == registry::tokenHash("OspfAreaType"));
    static_assert(registry::EnumTableOf<config::OspfAreaType>::typeName == "OspfAreaType");
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, EnumNamesAreForDiagnosticsOnly)
{
    static_assert(registry::enumMemberName<config::OspfAreaType>(1) == "STUB");
    static_assert(registry::enumMemberName<config::OspfAreaType>(2) == "NSSA");

    // Out of range is empty rather than undefined; a bad index reaches this from
    // a corrupt binary, where reading past the table would be worse than a blank.
    static_assert(registry::enumMemberName<config::OspfAreaType>(3).empty());
    static_assert(registry::enumMemberName<config::OspfAreaType>(0xFFFF).empty());
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, UnregisteredTypeHasNoEnumTable)
{
    static_assert(!registry::hasEnumSchemaV<int>);
    static_assert(!registry::hasEnumSchemaV<config::OspfAreaType*>);
    static_assert(registry::enumMemberCount<int>() == 0);
    static_assert(registry::findEnumMember<int>(registry::tokenHash("NORMAL")) == registry::ENUM_NOT_FOUND);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, TupleMemberIndexIsThePosition)
{
    static_assert(config::OspfAreaRange::count == 3);

    static_assert(config::OspfAreaRange::members[0] == registry::tokenHash("prefix"));
    static_assert(config::OspfAreaRange::members[1] == registry::tokenHash("notAdvertise"));
    static_assert(config::OspfAreaRange::members[2] == registry::tokenHash("cost"));

    static_assert(config::OspfAreaRange::names[0] == "prefix");
    static_assert(config::OspfAreaRange::names[2] == "cost");
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, TupleTablesAreParallelToTheTuple)
{
    static_assert(config::OspfAreaRange::members.size() == config::OspfAreaRange::count);
    static_assert(config::OspfAreaRange::names.size() == config::OspfAreaRange::count);
    static_assert(std::tuple_size_v<config::OspfAreaRange::Tuple> == config::OspfAreaRange::count);

    static_assert(std::is_same_v<
        std::tuple_element_t<1, config::OspfAreaRange::Tuple>, bool>);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, TupleAccessorMatchesTheNamedIndex)
{
    config::OspfAreaRange t{};

    t.notAdvertise() = true;
    t.cost() = 42u;

    EXPECT_TRUE(std::get<1>(t));
    ASSERT_TRUE(std::get<2>(t).has_value());
    EXPECT_EQ(*std::get<2>(t), 42u);

    EXPECT_TRUE(t.notAdvertise());
    EXPECT_EQ(*t.cost(), 42u);
}

TEST(Internal_ConfigSchemaTest, TupleTypeDoesNotIdentifyASchema)
{
    static_assert(std::is_same_v<
        config::OspfTrafEngInterface::Tuple, config::PolicyRouteMapMetricRange::Tuple>);

    // ...and they genuinely name their members differently, so answering one for
    // the other would resolve to the wrong element rather than merely be untidy.
    static_assert(config::OspfTrafEngInterface::members[0] != config::PolicyRouteMapMetricRange::members[0]);
    SUCCEED();
}

template <typename ENUM, ENUM F>
using SchemaAt = config::SchemaOf<typename config::ConfigRegistryOfT<ENUM>::template FieldTypeAt<F>>;

TEST(Internal_ConfigSchemaTest, FieldsSharingATupleTypeKeepSeparateSchemas)
{
    static_assert(std::is_same_v<
        SchemaAt<config::RouteMapSequence, config::RouteMapSequence::MATCH_METRIC>,
        config::PolicyRouteMapMetricRange>);

    // Named against the route-map schema, so its own members resolve...
    static_assert(config::findTupleMember<
        SchemaAt<config::RouteMapSequence, config::RouteMapSequence::MATCH_METRIC>>(
            registry::tokenHash("deviation")) == 1);

    // ...and the OSPF schema's members, which share the tuple type, do not.
    static_assert(config::findTupleMember<
        SchemaAt<config::RouteMapSequence, config::RouteMapSequence::MATCH_METRIC>>(
            registry::tokenHash("interfaceId")) == config::TUPLE_NOT_FOUND);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, TwoFieldsMayShareOneSchema)
{
    static_assert(std::is_same_v<
        SchemaAt<config::RouteMapSequence, config::RouteMapSequence::MATCH_METRIC>,
        SchemaAt<config::RouteMapSequence, config::RouteMapSequence::MATCH_EXTERNAL_METRIC>>);

    static_assert(config::findTupleMember<
        SchemaAt<config::RouteMapSequence, config::RouteMapSequence::MATCH_EXTERNAL_METRIC>>(
            registry::tokenHash("metric")) == 0);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, LiveFieldsResolveTheirMembers)
{
    static_assert(config::hasTupleSchemaV<SchemaAt<config::OspfArea, config::OspfArea::RANGE>>);
    static_assert(config::findTupleMember<SchemaAt<config::OspfArea, config::OspfArea::RANGE>>(
        registry::tokenHash("cost")) == 2);
    static_assert(config::tupleMemberName<SchemaAt<config::OspfArea, config::OspfArea::RANGE>>(0) == "prefix");

    static_assert(config::hasTupleSchemaV<SchemaAt<config::Eigrp, config::Eigrp::ADMIN_DISTANCE_RANGES>>);
    static_assert(config::hasTupleSchemaV<SchemaAt<config::Bgp, config::Bgp::BGP_LISTEN_RANGE>>);
    static_assert(config::hasTupleSchemaV<SchemaAt<config::Vrf, config::Vrf::ARP_STATIC_ENTRY>>);

    // A field stores the tuple its declared schema names, so the index a name
    // resolves to is a std::get into the shape actually held.
    static_assert(std::is_same_v<
        SchemaAt<config::OspfArea, config::OspfArea::RANGE>::Tuple, config::OspfAreaRange::Tuple>);
    SUCCEED();
}

TEST(Internal_ConfigSchemaTest, FieldWithoutSchemaReportsAbsent)
{
    static_assert(!config::hasTupleSchemaV<SchemaAt<config::Ospf, config::Ospf::ROUTER_ID>>);
    static_assert(config::findTupleMember<SchemaAt<config::Ospf, config::Ospf::ROUTER_ID>>(registry::tokenHash("prefix"))
                  == config::TUPLE_NOT_FOUND);
    static_assert(config::tupleMemberName<SchemaAt<config::Ospf, config::Ospf::ROUTER_ID>>(0).empty());
    SUCCEED();
}
}
