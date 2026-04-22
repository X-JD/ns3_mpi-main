#include "ns3/visible.h"

#include "ns3/vector-extensions.h"
#include "ns3/vector.h"

#include <cmath>
#include <iostream>

using namespace ns3;

bool
Sat_GS_Visible(Vector3D sat_pos, Vector3D GS_pos, double sat_visible_angle, double GS_visible_angle)
{
    Vector3D sat_GS = GS_pos - sat_pos;
    Vector3D GS_sat = sat_pos - GS_pos;

    double sat_GS_angle =
        acos(DotProduct(-1 * sat_pos, sat_GS) / (Magnitude(sat_pos) * Magnitude(sat_GS)));
    double GS_sat_angle =
        acos(DotProduct(GS_pos, GS_sat) / (Magnitude(GS_pos) * Magnitude(GS_sat)));

    return ((sat_GS_angle <= sat_visible_angle) && (GS_sat_angle <= GS_visible_angle));
}

bool
Sat_Sat_Visible(Vector3D sat_pos1, Vector3D sat_pos2, double ISL_max_length)
{
    Vector3D sat1_sat2 = sat_pos2 - sat_pos1;
    return (Magnitude(sat1_sat2) <= ISL_max_length);
}