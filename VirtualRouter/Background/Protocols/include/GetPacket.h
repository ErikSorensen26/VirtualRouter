#pragma once

#include <string>
#include <json.hpp>
#include <fstream>
#include <iostream>

using namespace std;

// Return a pre-defined packet
string GetPacket(string& group, string& type) {
    nlohmann::json json; 
    string Filename = "../VirtualRouter/Configs/Interface.json";
    std::ifstream File(Filename);
	if (File.is_open()) {
	    File >> json;
	    File.close();
	} else {
	    std::cout << "Failed to open file: " << Filename << std::endl;
	}
    return string(json["Packet"][group][type]);
}