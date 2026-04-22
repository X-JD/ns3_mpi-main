#ifndef OSPF_METRIC_HELPER_H
#define OSPF_METRIC_HELPER_H

#include "ns3/ospf-app.h"

#include <string>
#include <tuple>
#include <vector>

namespace ns3 {

uint32_t GetAdjMetric (const OspfApp::MetricsAdjList& metrices, uint32_t src, uint32_t dst);

void SetDirectedMetric (OspfApp::MetricsAdjList* metrices, uint32_t src, uint32_t dst, uint32_t metric);

void SetSymmetricMetric (OspfApp::MetricsAdjList* metrices, uint32_t a, uint32_t b, uint32_t metric);

void EnsureRingGridMetrics (OspfApp::MetricsAdjList* metrices,
                            uint32_t width,
                            uint32_t height,
                            uint32_t defaultMetric);

void PrintMetrices (OspfApp::MetricsAdjList* metrices);

OspfApp::MetricsAdjList ReadMetricFromFile (const std::string& filename);

void SetMetricFromFile (const std::string& filename,
                        std::vector<std::tuple<uint32_t, uint32_t, uint32_t>> changes);

} // namespace ns3

#endif /* OSPF_METRIC_HELPER_H */
