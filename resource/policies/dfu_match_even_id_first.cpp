extern "C" {
#if HAVE_CONFIG_H
#include <config.h>
#endif
}

#include "resource/policies/dfu_match_even_id_first.hpp"

namespace Flux {
namespace resource_model {

std::optional<vtx_t> find_parent_vtx(vtx_t child, subsystem_t subsystem, const resource_graph_t &g) 
{
    for (auto [edge, end] = in_edges(child, g); edge != end; ++edge) {
        if (g[*edge].subsystem == subsystem)
            return source(*edge, g);
    }
    return std::nullopt;
}

even_id_first_t::even_id_first_t ()
{
}

even_id_first_t::even_id_first_t (const std::string &name) : dfu_match_cb_t (name)
{
}

even_id_first_t::even_id_first_t (const even_id_first_t &o) : dfu_match_cb_t (o)
{
}

even_id_first_t &even_id_first_t::operator= (const even_id_first_t &o)
{
    dfu_match_cb_t::operator= (o);
    return *this;
}

even_id_first_t::~even_id_first_t ()
{
}

int even_id_first_t::dom_finish_graph (subsystem_t subsystem,
                                   const std::vector<Flux::Jobspec::Resource> &resources,
                                   const resource_graph_t &g,
                                   scoring_api_t &dfu)
{
    int score = MATCH_MET;
    fold::less comp;

    for (auto &resource : resources) {
        unsigned int qc = dfu.qualified_count (subsystem, resource.type);
        unsigned int count = calc_count (resource, qc);
        if (count == 0) {
            score = MATCH_UNMET;
            break;
        }
        dfu.choose_accum_best_k (subsystem, resource.type, count, comp);
    }
    dfu.set_overall_score (score);
    if (score != MATCH_MET) {
        errno = EBUSY;
        return -1;
    }
    return 0;
}

int even_id_first_t::dom_finish_slot (subsystem_t subsystem, scoring_api_t &dfu)
{
    std::vector<resource_type_t> types;
    dfu.resrc_types (subsystem, types);
    for (auto &type : types)
        dfu.choose_accum_all (subsystem, type, fold::less{});
    return 0;
}

int even_id_first_t::dom_finish_vtx (vtx_t u,
                                 subsystem_t subsystem,
                                 const std::vector<Flux::Jobspec::Resource> &resources,
                                 const resource_graph_t &g,
                                 scoring_api_t &dfu)
{
    int64_t score = MATCH_MET;
    fold::less comp;

    for (auto &resource : resources) {
        if (resource.type != g[u].type)
            continue;

        for (auto &c_resource : resource.with) {
            unsigned int qc = dfu.qualified_count (subsystem, c_resource.type);
            unsigned int count = calc_count (c_resource, qc);
            if (count == 0) {
                score = MATCH_UNMET;
                break;
            }

            std::cerr << "[even-policy] (selection)"
                      << " parent=" << g[u].name
                      << " choosing=" << count
                      << " type=" << c_resource.type
                      << " qualified=" << qc << '\n';

            dfu.choose_accum_best_k (subsystem, c_resource.type, count, comp);
        }
    }

    int64_t overall = score;
    int64_t parity = 0;

    if (score == MATCH_MET) {
        std::optional<vtx_t> parent = find_parent_vtx(u, subsystem, g);

        if (parent) {
            bool parent_is_odd = (g[*parent].id % 2) != 0;
            bool child_is_odd = (g[u].id % 2) != 0;

            if (parent_is_odd != child_is_odd)
                parity = 100000;
        }

        overall = MATCH_MET + parity + g[u].id + 1;
    }

    std::cerr << "[even-policy (score)]"
              << " name=" << g[u].name
              << " type=" << g[u].type
              << " id=" << g[u].id
              << " parity= " << parity
              << " score=" << overall
              << " matched=" << (score == MATCH_MET ? "yes" : "no")
              << '\n';

    dfu.set_overall_score (overall);
    decr();
    if (score != MATCH_MET) {
        errno = EBUSY;
        return -1;
    }
    return 0;
}

}  // namespace resource_model
}  // namespace Flux

/*
 * vi:tabstop=4 shiftwidth=4 expandtab
 */
