extern "C" {
#if HAVE_CONFIG_H
#include <config.h>
#endif
}

#include <array>
#include <string_view>
#include "resource/policies/dfu_match_greedy_cosched.hpp"

namespace Flux {
namespace resource_model {

static std::optional<vtx_t> find_parent_vtx(vtx_t child, subsystem_t subsystem, const resource_graph_t &g) 
{
    for (auto [edge, end] = in_edges(child, g); edge != end; ++edge) {
        if (g[*edge].subsystem == subsystem)
            return source(*edge, g);
    }
    return std::nullopt;
}

static constexpr int neutral_speedup = 100;
static constexpr int best_speedup = 110;

// We have to do everything with integers...
static constexpr std::array<std::string_view, 4> app_names{
    "job-a", "job-b", "job-c", "job-d",
};

// Rows are incoming apps. Columns are existing apps.
static constexpr int speedup[app_names.size ()][app_names.size ()] = {
    {100,  90, 105,  95}, // incoming A
    {110,  90,  95, 105}, // incoming B
    { 85, 115, 100,  95}, // incoming C
    { 92,  88, 103, 100}, // incoming D
};

// Function to map the app name to its speedup row
static std::optional<std::size_t> get_app_index (const Flux::Jobspec::Jobspec &jobspec)
{
    const auto job = jobspec.attributes.system.optional.find ("job");
    if (job == jobspec.attributes.system.optional.end () || !job->second.IsMap ())
        return std::nullopt;

    const auto name = job->second["name"];
    if (!name.IsScalar ())
        return std::nullopt;

    const std::string_view app{name.Scalar ()};
    for (std::size_t i = 0; i < app_names.size (); ++i) {
        if (app == app_names[i])
            return i;
    }
    return std::nullopt;
}

void greedy_cosched_t::prepare (
    const Flux::Jobspec::Jobspec &incoming,
    const resource_graph_db_t &db,
    const std::map<uint64_t, std::shared_ptr<job_info_t>> &jobs)
{
    m_domain_type.reset ();
    m_speedup_by_domain.clear ();

    const auto incoming_app = get_app_index (incoming);
    if (!incoming_app || incoming.resources.size () != 1) // we want only one resource request (no xor slots)
        return;

    const auto &domain = incoming.resources.front (); // the domain should be the "resource_type" of the cosched plugin
    if (domain.with.size () != 1 || domain.with.front ().type != slot_rt)
        return;

    const auto &slot = domain.with.front (); // each shot should only contain cores
    if (slot.with.size () != 1 || slot.with.front ().type != core_rt)
        return;

    m_domain_type = domain.type;
    const auto &graph = db.resource_graph;
    const auto subsystem = dom_subsystem ();

    for (const auto &[jobid, vertices] : db.metadata.by_jobid) {
        const auto existing_job = jobs.find (jobid);

        // We only want to check the jobs that have allocated resources
        if (existing_job == jobs.end ()
            || existing_job->second->state != job_lifecycle_t::ALLOCATED)
            continue;

        int predicted_speedup = neutral_speedup;
        if (!existing_job->second->jobspec_str.empty ()) {
            try {
                const Flux::Jobspec::Jobspec saved{existing_job->second->jobspec_str};
                if (const auto existing_job_app = get_app_index (saved))
                    predicted_speedup = speedup[*incoming_app][*existing_job_app];
            } catch (const Flux::Jobspec::parse_error &) {
                // Keep the neutral score for an unreadable saved jobspec
            }
        }

        for (const auto core : vertices) {
            if (graph[core].type != core_rt
                || !graph[core].schedule.allocations.contains (jobid))
                continue;

            auto parent = find_parent_vtx (core, subsystem, graph);
            while (parent && graph[*parent].type != *m_domain_type)
                parent = find_parent_vtx (*parent, subsystem, graph);

            if (!parent)
                continue;

            const auto [entry, inserted] =
                m_speedup_by_domain.try_emplace (*parent, predicted_speedup);
            if (!inserted && predicted_speedup < entry->second)
                entry->second = predicted_speedup;
        }
    }
}

greedy_cosched_t::greedy_cosched_t ()
{
}

greedy_cosched_t::greedy_cosched_t (const std::string &name) : dfu_match_cb_t (name)
{
}

greedy_cosched_t::greedy_cosched_t (const greedy_cosched_t &o) : dfu_match_cb_t (o)
{
}

greedy_cosched_t &greedy_cosched_t::operator= (const greedy_cosched_t &o)
{
    dfu_match_cb_t::operator= (o);
    return *this;
}

greedy_cosched_t::~greedy_cosched_t ()
{
}

int greedy_cosched_t::dom_finish_graph (subsystem_t subsystem,
                                   const std::vector<Flux::Jobspec::Resource> &resources,
                                   const resource_graph_t &g,
                                   scoring_api_t &dfu)
{
    int score = MATCH_MET;
    fold::greater comp;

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

int greedy_cosched_t::dom_finish_slot (subsystem_t subsystem, scoring_api_t &dfu)
{
    std::vector<resource_type_t> types;
    dfu.resrc_types (subsystem, types);
    for (auto &type : types)
        dfu.choose_accum_all (subsystem, type, fold::greater{});
    return 0;
}

int greedy_cosched_t::dom_finish_vtx (vtx_t u,
                                 subsystem_t subsystem,
                                 const std::vector<Flux::Jobspec::Resource> &resources,
                                 const resource_graph_t &g,
                                 scoring_api_t &dfu)
{
    int64_t score = MATCH_MET;
    fold::greater comp;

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
            dfu.choose_accum_best_k (subsystem, c_resource.type, count, comp);
        }
    }

    int64_t overall = score;
    if (score == MATCH_MET) {
        overall = MATCH_MET + g[u].id + 1;

        if (m_domain_type && g[u].type == *m_domain_type) {
            const auto preference = m_speedup_by_domain.find (u);
            const int predicted_speedup = preference == m_speedup_by_domain.end ()
                                            ? neutral_speedup
                                            : preference->second;
            overall = MATCH_MET + predicted_speedup;
        }
    }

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
