#ifndef DFU_MATCH_EVEN_ID_FIRST_HPP
#define DFU_MATCH_EVEN_ID_FIRST_HPP

#include <iostream>
#include <vector>
#include <numeric>
#include <map>
#include "resource/policies/base/dfu_match_cb.hpp"

namespace Flux {
namespace resource_model {

struct even_id_first_t : public dfu_match_cb_t {
    even_id_first_t ();
    even_id_first_t (const std::string &name);
    even_id_first_t (const even_id_first_t &o);
    even_id_first_t &operator= (const even_id_first_t &o);
    ~even_id_first_t ();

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
};

}  // namespace resource_model
}  // namespace Flux

#endif  // DFU_MATCH_EVEN_ID_FIRST_HPP

/*
 * vi:tabstop=4 shiftwidth=4 expandtab
 */
