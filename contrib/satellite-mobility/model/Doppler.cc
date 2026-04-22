#include "ns3/Doppler.h"

#include "ns3/ptr.h"
#include "ns3/satellite-position-mobility-model.h"
#include "ns3/vector-extensions.h"
#include "ns3/vector.h"

using namespace ns3;

double
FrequencyShift_lambda(const Vector3D& p1,
                      const Vector3D& p2,
                      const Vector3D& v1,
                      const Vector3D& v2,
                      double lambda)
{
    Vector3D delta_p = p1 - p2;
    Vector3D I_s = delta_p * (1 / Magnitude(delta_p));
    double f_d = DotProduct(v2 - v1, I_s) / lambda;
    return f_d; // 接收频率f_r = f_d + f，其中f为发射频率
}

double
FrequencyShift_f(const Vector3D& p1,
                 const Vector3D& p2,
                 const Vector3D& v1,
                 const Vector3D& v2,
                 double f)
{
    double lambda = 299792458 / f;
    return FrequencyShift_lambda(p1, p2, v1, v2, lambda);
}

double
FrequencyShift_lambda(const Ptr<SatellitePositionMobilityModel>& m1,
                      const Ptr<MobilityModel>& m2,
                      double lambda)
{
    return FrequencyShift_lambda(m1->GetPosition(),
                                 m2->GetPosition(),
                                 m1->GetVelocity(),
                                 m2->GetVelocity(),
                                 lambda);
}

double
FrequencyShift_f(const Ptr<SatellitePositionMobilityModel>& m1,
                 const Ptr<MobilityModel>& m2,
                 double f)
{
    double lambda = 299792458 / f;
    return FrequencyShift_lambda(m1->GetPosition(),
                                 m2->GetPosition(),
                                 m1->GetVelocity(),
                                 m2->GetVelocity(),
                                 lambda);
}
