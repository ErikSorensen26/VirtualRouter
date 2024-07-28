#pragma once

#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#include <fstream>
#include <thread>
#include <atomic>
#include <condition_variable>
#include <regex>
#include <cstdio>
#include <cmath>
#include <cstdio>
#include <memory>

#ifdef _WIN32
	#include <conio.h>
	#include <windows.h>
#else
	#include <curses.h>
	#include <unistd.h>
	#include <termios.h>
	#include <sys/ioctl.h>
	#include <fcntl.h>
#endif


#include <pugixml.hpp>
#include <json.hpp>

#include "Interface.h"

using json = nlohmann::json;
using namespace std;

struct Mode {
	// Normal
	string userExec = ">";
	string privilegedExec = "#";
	string globalConfiguration = "(config)#";
	string classMap = "(config-cmap)#";
	string dhcp = "(config-dhcp)#";
	string extendedACL = "(config-ext-nacl)";
	string flowExporter = "(config-flow-exporter)#";
	string flowMoniter = "(config-flow-moniter)#";
	string flowRecord = "(config-flow-record)#";

	// Interfaces
	string dialer = "(config-if)#";
	string ethernet = "(config-if)#";
	string fastEthernet = "(config-if)#";
	string gigabitEthernet = "(config-if)#";
	string loopback = "(config-if)#";
	string portchannel = "(config-if)#";
	string tunnel = "(config-if)#";
	string virtualTemplate = "(config-if)#";
	string vlan = "(config-if)#";
	string policyMap = "(config-pmap)#";
	string bgp = "(config-router)#";
	string eigrp = "(config-router)#";
	string ospf = "(config-router)#";
	string rip = "(config-router)#";
	string standardACL = "(config-std-nacl)#";
};

struct macList {
	vector<string> Ethernet;
	vector<string> FastEthernet;
	vector<string> GigabitEthernet;
};

struct com {
	string name, description;
};

class Configs{
public:
    Configs();
    void serializeToXml();
    vector<string> recoverXml();
    void processNode(const pugi::xml_node& node, std::string command);
	void saveCommand(vector<string>oldCommand, vector<string> command, bool changeMode, bool isList, bool configList);
	bool isVolitile(string& str);
	string getVolitileValue(string& command, string& com);
	void historyToGlobal();

	Mode mode;
	string hostname = "Router";
    string currentMode;
	string prevMode;

	pugi::xml_document doc;
    pugi::xml_node config_node;

	vector<string> physicalInterfaces;

	macList macAddressList;
	string OUI;
	
private:
	bool noMoreVol = false;
    bool moreChild = false;
	bool configMode;
	bool clear = false;
	string nonVolCommand;
	string curNonVolCommand;

	vector<string> volitileInputs{"WORD", "LINE", "A.B.C.D", "X:X:X:X::X", "X:X:X:X::X/<0-128>", "H.H.H", "x/y/z"};

    void ToXml();

	vector<pugi::xml_node> modeHistory;

	int level = 0;

	string test;

	pugi::xml_node prevConfig;

    vector<string> inputs{"ip", "subnet", "id", "value", "ipv6", "mac"};
    vector<string> recover;
};