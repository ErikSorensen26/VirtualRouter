#include "Terminal.h"

void Terminal::Process(string& command) {
	
	modeChange = false;
	string preProcessMode = currentMode;

	command = FixCommand(command);
	successCommand = false;
		
	vector<string> TEMPcommandStream = extractWords(command);
	vector<string> commandStream;
	
	bool line = false;
	for (int index = 0; index < TEMPcommandStream.size(); index++)  {
		if (!line) {
			commandStream.push_back(TEMPcommandStream[index]);
		} else {
			commandStream[commandStream.size() - 1] += " " + TEMPcommandStream[index];
		}
		if (index > 0) {
			if (oldCommandStream[index] == "LINE") {
				line = true;
			}
		}
	}
	
	if (commandStream.empty()) {
		return;
	}

	if (!help && (validCommand || matchPattern)) {
		cout << "\n" << command;
	}

	if (help) {
		return;
	}

	if (!run) {
		return;
	}
	if (command == "end" && currentMode != mode.userExec) {
		while (currentMode != mode.privilegedExec) {
			string exit = "exit";
			Process(exit);
		}
	}
	successCommand = true;

	


    if (currentMode == mode.userExec || currentMode == mode.privilegedExec) {
        if (command == "show history") {for (std::string str : history) {if (str != "") {cout << "\n  " + str;}}}
		if (command == "show clock") {cout << "\n" << time.GetTime();}
		if (command == "write memory") {
			if (!doc.save_file("../VirtualRouter/Dir/startup-config.xml")) {
        		std::cerr << "Error saving XML file" << std::endl;
    		}
		}
    }


	if (currentMode == mode.userExec) {
		if (command == "enable") {switchMode(mode.privilegedExec);}
		if (command == "exit") {exit(1);}
	}


	if (currentMode == mode.privilegedExec) {
		if (command == "configure terminal") {switchMode(mode.globalConfiguration); cout << "\nEnter configuration commands, one per line.  End with CNTL/Z.";}
		if (command == "exit") {switchMode(mode.userExec);}
	}


	if (currentMode == mode.globalConfiguration) {
		if (command == "exit") {switchMode(mode.privilegedExec);}	
		if (commandStream[0] == "interface") {
			string type = commandStream[1]; 
			string interfaceID_temp = commandStream[2];
			interfaceID = function->stringToNum(commandStream[2]);
			string intType;
			if ((type == "Ethernet" || type == "GigabitEthernet" || type == "FastEthernet") && physicalInterfaces.size() >= interfaceID) {
				intType = physicalInterfaces[interfaceID];
			} else {
				intType = "NO_INTERFACE";
			}
			getInterfaceMode(type);
			if (Interfaces->count(interfaceID) == 0) {
				(*Interfaces)[interfaceID] = std::make_shared<Interface>(intType, 1024, 1024);
			}
			CurrentInterface = Interfaces->at(interfaceID).get();
			string mac;
			if (commandStream[1] == "Ethernet" && macAddressList.Ethernet.size() == 9) {
				mac = macAddressList.Ethernet[interfaceID];
			} else if (commandStream[1] == "FastEthernet" && macAddressList.FastEthernet.size() == 9) {
				mac = macAddressList.FastEthernet[interfaceID];
			} else if (commandStream[1] == "GigabitEthernet" && macAddressList.GigabitEthernet.size() == 9) {
				mac = macAddressList.GigabitEthernet[interfaceID];
			} else if (commandStream[1] == "Dot11Radio") {
				mac = OUI + "0d";
				if (interfaceID < 10) {
					mac + "000" + interfaceID_temp;
				} else if (interfaceID < 100) {
					mac + "00" + interfaceID_temp;
				} else if (interfaceID < 1000) {
					mac + "0" + interfaceID_temp;
				} else {
					mac + interfaceID_temp;	
				}
			}
			CurrentInterface->macAddress = mac;
		}
	}

	if (currentMode == "(config-if)#") {
		if (command == "exit") {switchMode(mode.globalConfiguration);}
		if (commandStream[0] == "ip" && commandStream[1] == "address") {
			if (commandStream[2] != "dhcp") {
				CurrentInterface->setIPv4(commandStream[2], commandStream[3]);
			}
		}
		cout << CurrentInterface->Get().ip;
	}
	bool list = false;
	if (list) {
		listHistory.push_back(command);
	}
	if (commandStream[0] == "ip" && (commandStream[1] == "route" || commandStream[1] == "address")) {list = true;}

	if (preProcessMode != mode.userExec && preProcessMode != mode.privilegedExec && command != "error") {
		saveCommand(oldCommandStream, commandStream, modeChange, list, false);
	}

}