#include "ospf-metric-helper.h"

#include "ns3/simulator.h"

#include <fstream>
#include <iostream>
#include <sstream>

namespace ns3 {

uint32_t
GetAdjMetric (const OspfApp::MetricsAdjList& metrices, uint32_t src, uint32_t dst)
{
  if (src >= metrices.size ())
    {
      return 0;
    }

  for (const auto& [neighbor, metric] : metrices[src])
    {
      if (neighbor == dst)
        {
          return metric;
        }
    }
  return 0;
}

void
SetDirectedMetric (OspfApp::MetricsAdjList* metrices, uint32_t src, uint32_t dst, uint32_t metric)
{
  if (metrices == nullptr || src >= metrices->size ())
    {
      return;
    }

  auto& row = (*metrices)[src];
  for (auto it = row.begin (); it != row.end (); ++it)
    {
      if (it->first == dst)
        {
          if (metric == 0)
            {
              row.erase (it);
            }
          else
            {
              it->second = metric;
            }
          return;
        }
    }

  if (metric != 0)
    {
      row.emplace_back (dst, metric);
    }
}

void
SetSymmetricMetric (OspfApp::MetricsAdjList* metrices, uint32_t a, uint32_t b, uint32_t metric)
{
  if (metrices == nullptr || a >= metrices->size () || b >= metrices->size ())
    {
      return;
    }

  SetDirectedMetric (metrices, a, b, metric);
  SetDirectedMetric (metrices, b, a, metric);
}

void
EnsureRingGridMetrics (OspfApp::MetricsAdjList* metrices,
                       uint32_t width,
                       uint32_t height,
                       uint32_t defaultMetric)
{
  if (metrices == nullptr || width == 0 || height == 0 || metrices->size () != width * height)
    {
      return;
    }

  auto ensureEdgeMetric = [metrices, defaultMetric] (uint32_t a, uint32_t b) {
    uint32_t ab = GetAdjMetric (*metrices, a, b);
    uint32_t ba = GetAdjMetric (*metrices, b, a);
    if (ab != 0 || ba != 0)
      {
        return;
      }
    SetSymmetricMetric (metrices, a, b, defaultMetric);
  };

  for (uint32_t row = 0; row < height; ++row)
    {
      for (uint32_t col = 0; col < width; ++col)
        {
          uint32_t node = row * width + col;
          uint32_t right = row * width + ((col + 1) % width);
          uint32_t down = ((row + 1) % height) * width + col;
          ensureEdgeMetric (node, right);
          ensureEdgeMetric (node, down);
        }
    }
}

void
PrintMetrices (OspfApp::MetricsAdjList* metrices)
{
  if (metrices == nullptr)
    {
      return;
    }

  std::cout << "Time " << Simulator::Now ().GetSeconds () << std::endl;
  std::cout << "Current Metrices:" << std::endl;
  for (size_t i = 0; i < metrices->size (); i++)
    {
      for (size_t j = 0; j < metrices->size (); j++)
        {
          std::cout << GetAdjMetric (*metrices, static_cast<uint32_t> (i), static_cast<uint32_t> (j))
                    << " ";
        }
      std::cout << std::endl;
    }
}

OspfApp::MetricsAdjList
ReadMetricFromFile (const std::string& filename)
{
  std::vector<std::vector<uint32_t>> matrix;

  std::ifstream file (filename);
  if (!file.is_open ())
    {
      std::cerr << "Error: Cannot open file: " << filename << std::endl;
      return {};
    }

  std::string line;
  while (std::getline (file, line))
    {
      std::vector<uint32_t> row;
      std::istringstream iss (line);
      uint32_t val;
      while (iss >> val)
        {
          row.push_back (val);
        }
      if (!row.empty ())
        {
          matrix.push_back (row);
        }
    }
  file.close ();

  OspfApp::MetricsAdjList metrices (matrix.size ());
  for (size_t i = 0; i < matrix.size (); ++i)
    {
      for (size_t j = i; j < matrix.size (); ++j)
        {
          uint32_t metricIj = (j < matrix[i].size ()) ? matrix[i][j] : 0;
          uint32_t metricJi = (i < matrix[j].size ()) ? matrix[j][i] : 0;

          if (i == j)
            {
              if (metricIj != 0)
                {
                  SetDirectedMetric (&metrices,
                                     static_cast<uint32_t> (i),
                                     static_cast<uint32_t> (j),
                                     metricIj);
                }
              continue;
            }

          uint32_t metric = metricIj != 0 ? metricIj : metricJi;
          if (metric == 0)
            {
              continue;
            }
          SetSymmetricMetric (&metrices, static_cast<uint32_t> (i), static_cast<uint32_t> (j), metric);
        }
    }

  return metrices;
}

void
SetMetricFromFile (const std::string& filename,
                   std::vector<std::tuple<uint32_t, uint32_t, uint32_t>> changes)
{
  std::ifstream fileIn (filename);
  if (!fileIn.is_open ())
    {
      std::cerr << "Error: Cannot open file: " << filename << std::endl;
      return;
    }

  std::vector<std::vector<uint32_t>> metrices;
  std::string line;
  while (std::getline (fileIn, line))
    {
      std::vector<uint32_t> row;
      std::istringstream iss (line);
      uint32_t val;
      while (iss >> val)
        {
          row.push_back (val);
        }
      if (!row.empty ())
        {
          metrices.push_back (row);
        }
    }
  fileIn.close ();

  for (auto& [row, col, val] : changes)
    {
      if (row >= metrices.size () || col >= metrices.size ())
        {
          std::cerr << "Error: Index out of range! row: " << row << " col: " << col << std::endl;
          continue;
        }
      metrices[row][col] = val;
      metrices[col][row] = val;
    }

  std::ofstream fileOut (filename);
  if (!fileOut.is_open ())
    {
      std::cerr << "Error: Cannot write file: " << filename << std::endl;
      return;
    }

  for (auto& row : metrices)
    {
      for (size_t i = 0; i < row.size (); i++)
        {
          fileOut << row[i];
          if (i < row.size () - 1)
            {
              fileOut << " ";
            }
        }
      fileOut << "\n";
    }
  fileOut.close ();
}

} // namespace ns3
