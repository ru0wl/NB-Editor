#include "RorCalc.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ror::calc {

double springRateForFrequency(double sprungMassKg, double frequencyHz)
{
    const double omega = 2.0 * kPi * frequencyHz;
    return sprungMassKg * omega * omega;
}

double frequencyForSpring(double springRate, double sprungMassKg)
{
    if (springRate <= 0.0 || sprungMassKg <= 0.0) return 0.0;
    return std::sqrt(springRate / sprungMassKg) / (2.0 * kPi);
}

double dampingForRatio(double springRate, double sprungMassKg, double dampingRatio)
{
    if (springRate <= 0.0 || sprungMassKg <= 0.0) return 0.0;
    return 2.0 * dampingRatio * std::sqrt(springRate * sprungMassKg);
}

double dampingRatioFor(double springRate, double damping, double sprungMassKg)
{
    if (springRate <= 0.0 || sprungMassKg <= 0.0) return 0.0;
    return damping / (2.0 * std::sqrt(springRate * sprungMassKg));
}

double shockRateFromWheelRate(double wheelRate, double motionRatio)
{
    if (motionRatio <= 0.0) return 0.0;
    return wheelRate / (motionRatio * motionRatio);
}

ShockSuggestion suggestShock(double sprungMassKg, double frequencyHz, double dampingRatio, double motionRatio)
{
    ShockSuggestion out;
    out.frequencyHz = frequencyHz;
    out.ratio = dampingRatio;
    out.wheelRate = springRateForFrequency(sprungMassKg, frequencyHz);
    const double wheelDamping = dampingForRatio(out.wheelRate, sprungMassKg, dampingRatio);
    out.spring = shockRateFromWheelRate(out.wheelRate, motionRatio);
    out.damping = shockRateFromWheelRate(wheelDamping, motionRatio);
    out.staticSag = out.wheelRate > 0.0 ? sprungMassKg * kGravity / out.wheelRate : 0.0;
    return out;
}

double springFromMaterial(double youngModulusPa, double diameterM, double lengthM)
{
    if (lengthM <= 0.0) return 0.0;
    const double area = kPi * diameterM * diameterM * 0.25;
    return youngModulusPa * area / lengthM;
}

double forceFromStress(double stressPa, double diameterM)
{
    return stressPa * kPi * diameterM * diameterM * 0.25;
}

double breakForceForLoad(double massKg, double gForce, double safetyFactor)
{
    return massKg * kGravity * gForce * safetyFactor;
}

double stretchAtForce(double force, double springRate)
{
    return springRate > 0.0 ? force / springRate : 0.0;
}

double wheelCircumference(double radiusM)
{
    return 2.0 * kPi * radiusM;
}

double speedKmh(double rpm, double gearRatio, double differential, double wheelRadiusM)
{
    const double total = gearRatio * differential;
    if (total <= 0.0) return 0.0;
    const double wheelRpm = rpm / total;
    return wheelRpm * wheelCircumference(wheelRadiusM) * 60.0 / 1000.0;
}

double gearRatioForSpeed(double rpm, double speed, double differential, double wheelRadiusM)
{
    if (speed <= 0.0 || differential <= 0.0) return 0.0;
    const double wheelRpm = speed * 1000.0 / (60.0 * wheelCircumference(wheelRadiusM));
    return rpm / (wheelRpm * differential);
}

double powerKw(double torqueNm, double rpm)
{
    return torqueNm * rpm * 2.0 * kPi / 60.0 / 1000.0;
}

double powerHp(double torqueNm, double rpm)
{
    return powerKw(torqueNm, rpm) * 1.341022;
}

GearPlan planGears(int gears, double maxRpm, double topSpeedKmh, double firstGearSpeedKmh,
                   double differential, double wheelRadiusM)
{
    GearPlan plan;
    if (gears < 1 || maxRpm <= 0.0 || topSpeedKmh <= 0.0 || differential <= 0.0 || wheelRadiusM <= 0.0) return plan;
    const double first = std::clamp(firstGearSpeedKmh, 1.0, topSpeedKmh);
    for (int i = 0; i < gears; ++i) {
        const double t = gears == 1 ? 1.0 : static_cast<double>(i) / static_cast<double>(gears - 1);
        const double speed = first * std::pow(topSpeedKmh / first, t);
        const double ratio = gearRatioForSpeed(maxRpm, speed, differential, wheelRadiusM);
        plan.ratios.push_back(std::round(ratio * 1000.0) / 1000.0);
        plan.topSpeedKmh.push_back(speedKmh(maxRpm, plan.ratios.back(), differential, wheelRadiusM));
    }
    plan.reverse = plan.ratios.front();
    return plan;
}

double hydroFactorForStroke(double strokeM, double restLengthM)
{
    return restLengthM > 0.0 ? strokeM / restLengthM : 0.0;
}

std::string number(double value, int maxDecimals)
{
    if (!std::isfinite(value)) return "0";
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", maxDecimals, value);
    std::string text = buffer;
    if (text.find('.') != std::string::npos) {
        while (!text.empty() && text.back() == '0') text.pop_back();
        if (!text.empty() && text.back() == '.') text.pop_back();
    }
    if (text == "-0") text = "0";
    return text;
}

} // namespace ror::calc
