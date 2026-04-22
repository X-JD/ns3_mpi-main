#include "nrm-data-structs.h"

// Already included via nrm-data-structs.h
// #include <nlohmann/json.hpp>

namespace ns3
{

// Implementation of the serialization function
std::string
SerializeNrmInputDataToJson(const NrmInputData& data)
{
    // Use nlohmann/json to convert the C++ struct to a JSON object
    nlohmann::json j = data;

    // Convert the JSON object to a string (with indentation for readability)
    // Use -1 for no indentation if performance is critical
    return j.dump(4); // 4 spaces for indentation
}

// Implementation of other methods (if any) for the structs defined in the header can go here.
// For now, it might remain empty if the structs are simple data containers.

} // namespace ns3