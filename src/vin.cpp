#include "vin.h"

struct Wmi {
  const char* prefix;
  const char* maker;
};

// Longer prefixes first where they overlap. Not complete: common makers in Europe/Turkey.
static const Wmi WMIS[] = {
    {"NMT", "Toyota"},    {"NM0", "Ford"},       {"NM4", "Ford"},       {"NLH", "Hyundai"},
    {"NLA", "Honda"},     {"NMA", "Mercedes"},   {"NLR", "Otokar"},     {"NL1", "TOGG"},
    {"VF1", "Renault"},   {"VF3", "Peugeot"},    {"VF7", "Citroen"},    {"VR3", "Peugeot"},
    {"VR7", "Citroen"},   {"VXK", "Opel"},       {"VF6", "Renault"},    {"UU1", "Dacia"},
    {"WVW", "Volkswagen"},{"WV1", "Volkswagen"}, {"WV2", "Volkswagen"}, {"3VW", "Volkswagen"},
    {"WAU", "Audi"},      {"WUA", "Audi"},       {"TRU", "Audi"},       {"WBA", "BMW"},
    {"WBS", "BMW M"},     {"WMW", "MINI"},       {"WDB", "Mercedes"},   {"WDD", "Mercedes"},
    {"W1K", "Mercedes"},  {"W1N", "Mercedes"},   {"WP0", "Porsche"},    {"WP1", "Porsche"},
    {"W0L", "Opel"},      {"W0V", "Opel"},       {"WF0", "Ford"},       {"TMB", "Skoda"},
    {"VSS", "Seat"},      {"VSE", "Cupra"},      {"ZFA", "Fiat"},       {"ZAR", "Alfa Romeo"},
    {"ZFF", "Ferrari"},   {"ZHW", "Lamborghini"},{"SAL", "Land Rover"}, {"SAJ", "Jaguar"},
    {"YV1", "Volvo"},     {"YS3", "Saab"},       {"SB1", "Toyota"},     {"JT", "Toyota"},
    {"JHM", "Honda"},     {"SHH", "Honda"},      {"JN1", "Nissan"},     {"SJN", "Nissan"},
    {"VSK", "Nissan"},    {"JMZ", "Mazda"},      {"JF1", "Subaru"},     {"JS", "Suzuki"},
    {"TSM", "Suzuki"},    {"JMB", "Mitsubishi"}, {"KMH", "Hyundai"},    {"TMA", "Hyundai"},
    {"KNA", "Kia"},       {"KNE", "Kia"},        {"U5Y", "Kia"},        {"KL", "Chevrolet"},
    {"5YJ", "Tesla"},     {"LRW", "Tesla"},      {"XW8", "Volkswagen"}, {"1G", "GM"},
    {"1F", "Ford"},       {"2T", "Toyota"},
};

const char* makerFromVin(const String& vin) {
  if (vin.length() < 3) return "";
  for (const Wmi& w : WMIS) {
    size_t n = strlen(w.prefix);
    if (strncmp(vin.c_str(), w.prefix, n) == 0) return w.maker;
  }
  return "";
}
