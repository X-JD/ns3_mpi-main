// 用于生成或读取TLE
#ifndef TLE_H
#define TLE_H

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/mobility-module.h"
#include "ns3/node-container.h"
#include "ns3/point-to-point-module.h"
#include "ns3/satellite-position-helper.h"
#include "ns3/satellite-position-mobility-model.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>

using namespace ns3;

NodeContainer
TLE_read(std::string filename);

#endif