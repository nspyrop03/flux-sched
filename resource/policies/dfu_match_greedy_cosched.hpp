#ifndef DFU_MATCH_GREEDY_COSCHED_HPP
#define DFU_MATCH_GREEDY_COSCHED_HPP

#include <iostream>
#include <vector>
#include <numeric>
#include <map>
#include "resource/policies/base/dfu_match_cb.hpp"
#include "resource/jobinfo/jobinfo.hpp"
#include "resource/store/resource_graph_store.hpp"

namespace Flux {
namespace resource_model {

struct greedy_cosched_t : public dfu_match_cb_t {
    greedy_cosched_t ();
    greedy_cosched_t (const std::string &name);
    greedy_cosched_t (const greedy_cosched_t &o);
    greedy_cosched_t &operator= (const greedy_cosched_t &o);
    ~greedy_cosched_t ();

    int dom_finish_graph (subsystem_t subsystem,
                          const std::vector<Flux::Jobspec::Resource> &resources,
                          const resource_graph_t &g,
                          scoring_api_t &dfu) override;
    int dom_finish_vtx (vtx_t u,
                        subsystem_t subsystem,
                        const std::vector<Flux::Jobspec::Resource> &resources,
                        const resource_graph_t &g,
                        scoring_api_t &dfu) override;

    int dom_finish_slot (subsystem_t subsystem, scoring_api_t &dfu) override;

public:
    void prepare (const Flux::Jobspec::Jobspec &incoming,
                  const resource_graph_db_t &db,
                  const std::map<uint64_t, std::shared_ptr<job_info_t>> &jobs);

private:
    std::optional<resource_type_t> m_domain_type;
    std::map<vtx_t, int> m_speedup_by_domain;
};

}  // namespace resource_model
}  // namespace Flux

#endif  // DFU_MATCH_greedy_cosched_t_HPP

/*
 * vi:tabstop=4 shiftwidth=4 expandtab
 */
