#pragma once

#include "inventory.hpp"

namespace sysinfo {

ServiceAdvice service_advice(View name, DWORD service_type);
View service_impact_name(ServiceImpact impact);
View service_impact_label(ServiceImpact impact);
View service_advice_basis(const ServiceAdvice& advice);

} // namespace sysinfo
