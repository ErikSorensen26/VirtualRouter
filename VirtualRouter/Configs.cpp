#include "Configs.h"

Configs::Configs() {
    pugi::xml_parse_result config = doc.load_file("../VirtualRouter/Dir/startup-config.xml");
    if (!config) {
        std::cerr << "Error loading XML file: " << config.description() << std::endl;
        return;
    }
    config_node = doc.child("config");
    modeHistory.push_back(config_node);

    json intJson;

    string intFilename = "../VirtualRouter/Configs/Interface.json";
    std::ifstream intFile(intFilename);
	if (intFile.is_open()) {
	    intFile >> intJson;
	    intFile.close();
	} else {
	    std::cerr << "Failed to open file: " << intFilename << std::endl;
	}
    for (auto obj : intJson) {
        physicalInterfaces.push_back(obj);
    }

    json macJson;

    string macFilename = "../VirtualRouter/Configs/mac.json";
    std::ifstream macFile(macFilename);
    if (macFile.is_open()) {
        macFile >> macJson;
        macFile.close();
    } else {
        std::cerr << "Failed to open file: " << macFilename << std::endl;
    }
    OUI = macJson["OUI"];
    for (auto obj : macJson["Ethernet"]) {
        macAddressList.Ethernet.push_back(obj);
    }
    for (auto obj : macJson["FastEthernet"]) {
        macAddressList.FastEthernet.push_back(obj);
    }
    for (auto obj : macJson["GigabitEthernet"]) {
        macAddressList.GigabitEthernet.push_back(obj);
    }

}

void Configs::processNode(const pugi::xml_node& node, std::string command) {
    noMoreVol = false;
    moreChild = false;

    string prevCommand;

    string root = "config";

    if (!node.text()) {
        command += " " + std::string(node.name());
        curNonVolCommand += " " + std::string(node.name());
    } else {
        bool contains = false;
        for (string& str : inputs) {
            if (str == node.name()) {
                contains = true;
            }
        }
        if (!contains) {
            command += " " + std::string(node.name());
        }
    }

    for (pugi::xml_attribute attr = node.first_attribute(); attr; attr = attr.next_attribute()) {
        command += " " + std::string(attr.value());
    }

    if (node.text()) {
        command += " " + std::string(node.text().get());
    }
    if (node.first_attribute()) {
        recover.push_back(command);
        command.clear();
        nonVolCommand = curNonVolCommand;
        curNonVolCommand.clear();
    }
    bool has_child_elements = false;
    for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling()) {
        if (child.type() == pugi::node_element) {
            has_child_elements = true;
            std::string child_command = command;
            processNode(child, child_command);
            if (command == nonVolCommand) {
                noMoreVol = true;
            }
            if (noMoreVol) {
                int numChild = 0;
                string num = child.name();
                for (pugi::xml_node node : child.children()) {
                        numChild++;
                }
                if (numChild > 1) {moreChild = true;}
            }
            if (node.parent().name() != root && !moreChild) {
                return;
            }
        } else if (!has_child_elements && node.parent().name() != root) {
            pugi::xml_node sibling = node.next_sibling();
            while (sibling) {
                if (sibling.type() == pugi::node_element) {
                    std::string sibling_command = command;
                    processNode(sibling, sibling_command);
                    if (command == nonVolCommand) {
                        noMoreVol = true;
                    }
                    if (noMoreVol) {
                        int numChild = 0;
                        string num = child.name();
                        for (pugi::xml_node node : child.parent().children()) {numChild++;}
                        if (numChild > 1) {moreChild = true;}
                    }
                    if (node.parent().name() != root && node.text() && !moreChild) {
                        return;
                    }
                }
                sibling = sibling.next_sibling();
            }
        }
    }
    if (!has_child_elements && !command.empty()) {
        recover.push_back(command);
        command.clear();
        nonVolCommand = curNonVolCommand;
        curNonVolCommand.clear();
    }
}

vector<string> Configs::recoverXml() {
    recover.clear();
    config_node = doc.child("config");

    for (pugi::xml_node node = config_node.first_child(); node; node = node.next_sibling()) {
        processNode(node, "");
    }
    return recover;
}

void Configs::serializeToXml() {

}

void Configs::saveCommand(vector<string> oldCommand, vector<string> command, bool changeMode, bool isList, bool configList) {
    bool runMatch = false;
    bool New = false;
    clear = false;
    if (oldCommand.empty()) { return; }
    pugi::xml_node save = config_node;

    int volNum = 0;
    if (command[0] != "exit" && currentMode != mode.privilegedExec && currentMode != mode.userExec) {
        int vol = 0;
        for (int index = 0; index < command.size(); index++) {
            if (isVolitile(oldCommand[index])) {
                vol++;
                if (vol > 1) {
                    break;
                }
            } else {
                vol = 0;
            }
        }
        for (int index = 0; index < command.size(); index++) {
            if (!isVolitile(oldCommand[index])) {
                pugi::xml_node child = config_node.child(command[index].c_str());
                if (!child) {
                    child = config_node.append_child(command[index].c_str());
                }
                config_node = child;
            } else if (isVolitile(oldCommand[index])) {
                if (!runMatch) {
                    bool isNew = false;
                    bool match = true;
                    int numChild = 0;
                    for (pugi::xml_node conf_node : config_node.parent().children()) {
                        match = true;
                        numChild = 0;
                        if (isList && !New) {
                            int ind = index;
                            int forInd = index;
                            pugi::xml_node child = conf_node;
                            test = child.name();
                            for (int num = index; num < command.size(); num++) {
                                int chn = 0;
                                if (!match) {
                                    break;
                                }
                                for (pugi::xml_node node : child.children()) {
                                    test = node.name();
                                    test = node.text().as_string();
                                    if (chn == (num - forInd)) {
                                        if (command[ind] == node.text().as_string()) {
                                            match = true;
                                            ind++;
                                        } else if (command[ind] == node.name()) {
                                            match = true;   
                                            ind++;
                                            child = node;
                                            forInd = ind;
                                            test = child.name();
                                        } else {
                                            match = false;
                                        }
                                    }
                                    chn++;
                                }
                                if (chn == 0) {
                                    match = false;
                                    break;
                                }
                            }
                            if (match) {
                                config_node = conf_node;
                                break;
                            }
                        }
                    }
                    if (!match) {
                        for (pugi::xml_node node : config_node.children()) {
                            if (node.text()) {
                                numChild++;
                            }
                        }
                        if (numChild != 0) {
                            config_node = config_node.parent().append_child(command[index - 1].c_str());
                            isNew = true;
                        }
                    }
                    runMatch = true;
                    if (isNew) { New = true; }
                }
                test = config_node.name();
                if (changeMode) {
                    config_node = config_node.parent();
                    pugi::xml_node child;
                    for (pugi::xml_node node : config_node.children(command[index - 1].c_str())) {
                        if (!node.first_attribute()) {
                            node.append_attribute(getVolitileValue(oldCommand[index], command[index]).c_str()).set_value(command[index].c_str());
                            child = node;
                            break;
                        }
                        for (pugi::xml_attribute attr : node.attributes()) {
                            if (std::string(attr.name()) == getVolitileValue(oldCommand[index], command[index]) && std::string(attr.value()) == command[index]) {
                                child = node;
                                break;
                            }
                        }
                    }
                    if (!child) {
                        child = config_node.append_child(command[index - 1].c_str());
                        child.append_attribute(getVolitileValue(oldCommand[index], command[index]).c_str()).set_value(command[index].c_str());
                    }
                    config_node = child;
                } else if (command.size() <= 2 || oldCommand[index] == "LINE") {
                    if (!config_node.first_attribute()) {
                        config_node.append_attribute(getVolitileValue(oldCommand[index], command[index]).c_str()).set_value(command[index].c_str());
                    } else {
                        config_node.attribute(getVolitileValue(oldCommand[index], command[index]).c_str()).set_value(command[index].c_str());
                    }
                } else {
                    pugi::xml_node child = config_node.child(getVolitileValue(oldCommand[index], command[index]).c_str());
                    if (!child) {
                        child = config_node.append_child(getVolitileValue(oldCommand[index], command[index]).c_str());
                        child.append_child(pugi::node_pcdata).set_value(command[index].c_str());
                    } else {
                        if (std::string(child.text().get()) != command[index]) {
                            child.text().set(command[index].c_str());
                        }
                    }
                    config_node = child.parent();
                }
                volNum++;
            }
        }
    }
    if (changeMode && currentMode != mode.privilegedExec && currentMode != mode.userExec) {
        if (command[0] == "exit") {
            modeHistory.pop_back();
            config_node = modeHistory[modeHistory.size() - 1];
        } else {
            modeHistory.push_back(config_node);
        }
    } else {
        config_node = save;
    }
    doc.save(std::cout);
    std::cout << std::endl;
}




bool Configs::isVolitile(string& command) {
    if (config_node.name() == "config") {
        configMode = true;
    } else {configMode = false;}
    for (string str : volitileInputs) {
        if (command == str) {
            return true;
        }
    }
    if (command[0] == '<' && command != "<cr>") {
        return true;
    }
    return false;
}

string Configs::getVolitileValue(string& command, string& com) {
    if (command == "WORD") {return "value";}
    if (command == "LINE") {return "value";}
    if (command == "A.B.C.D") {
        vector<int> ip{0, 0, 0, 0};
    #ifdef _WIN32
        sscanf_s(com.c_str(), "%d.%d.%d.%d", &ip[0], &ip[1], &ip[2], &ip[3]);
    #else
        sscanf(com.c_str(), "%d.%d.%d.%d", &ip[0], &ip[1], &ip[2], &ip[3]);
    #endif
        for (int num : ip) {
            if (num == 255) {
                return "subnet";
            }
        }
        return "ip";
    }
    if (command == "X:X:X:X::X" || command == "X:X:X:X::X/<0-128>") {return "ipv6";}
    if (command == "H.H.H") {return "mac";}
    if (command == "x/y/x") {return "xyz";}
    if (command[0] == '<') { return "id"; }
    return "";
}


void Configs::historyToGlobal() {
    prevConfig = config_node;
    modeHistory.clear();
    modeHistory.push_back(config_node.root().child("config"));
    config_node = config_node.root().child("config");
}












void Configs::ToXml() {
    doc.reset(); // Clear existing document
    pugi::xml_node config_node = doc.append_child("config");

    // Reusable node for creating elements
    pugi::xml_node current_node = config_node;

    // Hostname
    current_node = current_node.append_child("hostname");
    current_node.append_child(pugi::node_pcdata).set_value("Router1");

    // VRF definition CUSTOMER_A
    current_node = config_node.append_child("vrf");
    current_node.append_attribute("name").set_value("CUSTOMER_A");
    current_node.append_child("description").append_child(pugi::node_pcdata).set_value("Customer A VRF");

    // IPv4 address-family
    current_node = current_node.append_child("address-family");
    current_node.append_attribute("type").set_value("ipv4");
    current_node.append_child("route-target-export").append_child(pugi::node_pcdata).set_value("65002:100");
    current_node.append_child("route-target-import").append_child(pugi::node_pcdata).set_value("65001:100");

    // IPv7 address-family
    current_node = config_node.child("vrf").append_child("address-family");
    current_node.append_attribute("type").set_value("ipv7");
    current_node.append_child("route-target-export").append_child(pugi::node_pcdata).set_value("65001:100");
    current_node.append_child("route-target-import").append_child(pugi::node_pcdata).set_value("65001:100");

    // Interface GigabitEthernet0/0
    current_node = config_node.append_child("interface");
    current_node.append_attribute("name").set_value("GigabitEthernet0/0");
    current_node.append_child("description").append_child(pugi::node_pcdata).set_value("LAN Interface");

    // IP configuration for GigabitEthernet0/0
    current_node = current_node.append_child("ip");
    current_node.append_child("vrf").append_child(pugi::node_pcdata).set_value("CUSTOMER_A");
    current_node.append_child("address").append_child(pugi::node_pcdata).set_value("192.168.1.1");
    current_node.append_child("subnet-mask").append_child(pugi::node_pcdata).set_value("255.255.255.0");

    // Interface GigabitEthernet0/1
    current_node = config_node.append_child("interface");
    current_node.append_attribute("name").set_value("GigabitEthernet0/1");
    current_node.append_child("description").append_child(pugi::node_pcdata).set_value("WAN Interface");

    // IP configuration for GigabitEthernet0/1
    current_node = current_node.append_child("ip");
    current_node.append_child("address").append_child(pugi::node_pcdata).set_value("10.0.0.1");
    current_node.append_child("subnet-mask").append_child(pugi::node_pcdata).set_value("255.255.255.0");

    // Router OSPF 1 VRF CUSTOMER_A
    current_node = config_node.append_child("router");
    current_node.append_attribute("name").set_value("ospf");
    current_node.append_attribute("vrf").set_value("CUSTOMER_A");
    current_node.append_child("router-id").append_child(pugi::node_pcdata).set_value("1.1.1.1");

    // IP DHCP pool LAN VRF CUSTOMER_A
    current_node = config_node.append_child("ip-dhcp-pool");
    current_node.append_attribute("name").set_value("LAN");
    current_node.append_attribute("vrf").set_value("CUSTOMER_A");
    current_node.append_child("network").append_child(pugi::node_pcdata).set_value("192.168.1.0 255.255.255.0");
    current_node.append_child("default-router").append_child(pugi::node_pcdata).set_value("192.168.1.1");
    current_node.append_child("dns-server").append_child(pugi::node_pcdata).set_value("8.8.8.8");

    // IP Route VRF CUSTOMER_A
    current_node = config_node.append_child("ip-route");
    current_node.append_attribute("vrf").set_value("CUSTOMER_A");
    current_node.append_child(pugi::node_pcdata).set_value("0.0.0.0 0.0.0.0 10.0.0.254");

    // IPv6 Router OSPF 1 VRF CUSTOMER_A
    current_node = config_node.append_child("ipv6-router");
    current_node.append_attribute("name").set_value("ospf");
    current_node.append_attribute("vrf").set_value("CUSTOMER_A");
    current_node.append_child("router-id").append_child(pugi::node_pcdata).set_value("1.1.1.1");

    // Access-list 101
    current_node = config_node.append_child("access-list");
    current_node.append_attribute("number").set_value("101");

    // Access-list entries
    pugi::xml_node access_list_entry_node1 = current_node.append_child("entry");
    access_list_entry_node1.append_attribute("action").set_value("permit");
    access_list_entry_node1.append_child("protocol").append_child(pugi::node_pcdata).set_value("tcp");
    access_list_entry_node1.append_child("source").append_child(pugi::node_pcdata).set_value("any");
    access_list_entry_node1.append_child("destination").append_child(pugi::node_pcdata).set_value("host 192.168.1.10");
    access_list_entry_node1.append_child("port").append_child(pugi::node_pcdata).set_value("eq 80");

    pugi::xml_node access_list_entry_node2 = current_node.append_child("entry");
    access_list_entry_node2.append_attribute("action").set_value("deny");
    access_list_entry_node2.append_child("protocol").append_child(pugi::node_pcdata).set_value("ip");
    access_list_entry_node2.append_child("source").append_child(pugi::node_pcdata).set_value("any");
    access_list_entry_node2.append_child("destination").append_child(pugi::node_pcdata).set_value("any");

    // Route-map CUSTOMER_A_MAP
    current_node = config_node.append_child("route-map");
    current_node.append_attribute("name").set_value("CUSTOMER_A_MAP");

    pugi::xml_node route_map_entry_node = current_node.append_child("entry");
    route_map_entry_node.append_attribute("number").set_value("10");

    pugi::xml_node match_node = route_map_entry_node.append_child("match");
    match_node.append_attribute("type").set_value("ip");

    pugi::xml_node match_address_node = match_node.append_child("address");
    match_address_node.append_attribute("type").set_value("101");

    pugi::xml_node set_node = route_map_entry_node.append_child("set");
    set_node.append_child("vrf").append_child(pugi::node_pcdata).set_value("CUSTOMER_A");

    // Interface GigabitEthernet0/2
    current_node = config_node.append_child("interface");
    current_node.append_attribute("name").set_value("GigabitEthernet0/2");
    current_node.append_child("description").append_child(pugi::node_pcdata).set_value("DMZ Interface");

    // IP configuration for GigabitEthernet0/2
    current_node = current_node.append_child("ip");
    current_node.append_child("vrf").append_child(pugi::node_pcdata).set_value("CUSTOMER_A");
    current_node.append_child("address").append_child(pugi::node_pcdata).set_value("172.16.0.1");
    current_node.append_child("subnet-mask").append_child(pugi::node_pcdata).set_value("255.255.255.0");

    // IP NAT inside source list 101 interface GigabitEthernet0/1 overload
    current_node = config_node.append_child("ip-nat");
    current_node.append_attribute("operation").set_value("inside-source");

    current_node = current_node.append_child("source");
    current_node.append_child("list").append_child(pugi::node_pcdata).set_value("101");
    current_node.append_child("interface").append_child(pugi::node_pcdata).set_value("GigabitEthernet0/1");
    current_node.append_child("overload");

    // Save XML to string and print
    doc.save(std::cout);
    std::cout << std::endl;
}
