/***************************************************
* AtmosFear 2.1
* Characters.cpp
*
* Resources, Files and Memory Management
*
*/

#include "Hunt.h"
#include "Targa.h"

#include <iostream>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <fstream>
#include <string>
#include <cstdlib>


class script_error : public std::exception
{
private:
	std::string m_What;
	uint32_t	m_Line;
	std::string m_Where;

public:

	script_error(const std::string& _what, const std::string& _where = "", uint32_t _line = 0) :
		m_What(_what),
		m_Line(_line),
		m_Where(_where)
	{}

	std::string what()
	{
		std::stringstream ss;
		ss << "Where: " << m_Where << "\r\n";
		ss << "At Line: " << m_Line << "\r\n";
		ss << m_What << "\r\n";
		return ss.str();
	}
};


uint32_t g_ScriptLine = 0;


void ReadWeapons(FILE*);
void ReadCharacters(FILE*);


/*
! DEPRECATED !
This function is deprecated and set for removal in future versions
! WARNING !
This is a kludge meant to support the original games method of loading resources via the _RES file.

Construct an AreaInfo object and return it with the correct information stored for use by the menu,
this is a backwards compatability function to support the original vanilla _RES and file structure.
*/
AreaInfo MakeOldAreaInfo(int index, int price)
{
	std::stringstream ss;
	AreaInfo a;

	// Set the cost (required score) rank and the dinosaurs available
	a.m_Price = price;
	a.m_Rank = RANK_BEGINNER; // Not used in vanilla
	a.m_DinosAvail.clear(); // Not used currently but empty would mean [all]

	// Load the description (linux_fopen: case-insensitive paths)
	ss << "huntdat/menu/txt/area" << index << ".txt";
	FILE* f = fopen(ss.str().c_str(), "r");

	if (f)
	{
		char lbuf[1024];
		while (fgets(lbuf, sizeof(lbuf), f))
		{
			std::string line = lbuf;
			while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
				line.pop_back();
			a.m_Description.push_back(line);
		}
		fclose(f);
	}
	else
	{
		std::cout << "! Warning !\tIn `MakeOldAreaInfo(index=" << index << ", price=" << price << ")`\r\n";
		std::cout << " -> Failed to open the area description file : '" << ss.str() << "'" << std::endl;
	}

	ss.str(""); ss.clear();
	ss << "Area " << index;

	// Set the readable name
	if (a.m_Description.size() > 0)
		a.m_Name = a.m_Description[0];
	else
		a.m_Name = ss.str();

	// Set the project name (filename for .MAP and .RSC files)
	ss.str(""); ss.clear();
	ss << "area" << index;
	a.m_ProjectName = ss.str();

	// Load the map thumbnail
	ss.str(""); ss.clear();
	ss << "huntdat/menu/pics/area" << index << ".tga";
	LoadPicture(a.m_Thumbnail, ss.str());

	// Make sure the map exists
	ss.str(""); ss.clear();
	ss << "huntdat/areas/area" << index << ".map";
	{
		FILE* mf = fopen(ss.str().c_str(), "r");
		a.m_Valid = mf != nullptr;
		if (mf) fclose(mf);
	}

	return a;
}


void ReadWeapons(FILE* stream)
{
	char line[256], * value;
	std::string sline = "";

	while (fgets(line, 255, stream))
	{
		g_ScriptLine++;
		if (strstr(line, "}")) break;
		if (strstr(line, "{"))
		{
			WeapInfo wi;

			std::stringstream spp;

			while (fgets(line, 255, stream))
			{
				g_ScriptLine++;
				sline = line;

				if (strstr(line, "}")) break;
				if (sline.empty()) continue;
				if (line[0] == ';') continue;

				value = strstr(line, "=");
				if (!value)
					throw script_error("Was expecting member assignment.", "ReadWeapons()", g_ScriptLine);
				value++;

				if (strstr(line, "power"))  wi.m_Power = (float)atof(value);
				if (strstr(line, "prec"))   wi.m_Prec = (float)atof(value);
				if (strstr(line, "loud"))   wi.m_Loud = (float)atof(value);
				if (strstr(line, "rate"))   wi.m_Rate = (float)atof(value);
				if (strstr(line, "shots"))  wi.m_Shots = atoi(value);
				if (strstr(line, "reload")) wi.m_Reload = atoi(value);
				if (strstr(line, "trace"))  wi.m_TraceC = atoi(value) - 1;
				if (strstr(line, "optic"))  wi.m_Optic = (float)atof(value);
				if (strstr(line, "fall"))   wi.m_Fall = atoi(value);
				if (strstr(line, "price"))	wi.m_Price = atoi(value);
				if (strstr(line, "rank"))	wi.m_Rank = atoi(value);

				if (strstr(line, "name")) {
					value = strstr(line, "'"); if (!value) throw std::runtime_error("Script loading error");
					{ size_t _vl = strlen(value); while (_vl > 0 && (value[_vl-1] == '\r' || value[_vl-1] == '\n')) value[--_vl] = 0; if (_vl > 0 && value[_vl-1] == '\'') value[--_vl] = 0; }
					wi.m_Name = &value[1];
				}

				if (strstr(line, "file")) {
					value = strstr(line, "'"); if (!value) throw std::runtime_error("Script loading error");
					{ size_t _vl = strlen(value); while (_vl > 0 && (value[_vl-1] == '\r' || value[_vl-1] == '\n')) value[--_vl] = 0; if (_vl > 0 && value[_vl-1] == '\'') value[--_vl] = 0; }
					wi.m_FilePath = &value[1];
				}

				if (strstr(line, "pic")) {
					value = strstr(line, "'"); if (!value) throw std::runtime_error("Script loading error");
					{ size_t _vl = strlen(value); while (_vl > 0 && (value[_vl-1] == '\r' || value[_vl-1] == '\n')) value[--_vl] = 0; if (_vl > 0 && value[_vl-1] == '\'') value[--_vl] = 0; }
					wi.m_BulletFilePath = &value[1];
				}
			}

			spp << "huntdat/menu/pics/weapon" << (g_WeapInfo.size() + 1) << ".tga";
			LoadPicture(wi.m_Thumbnail, spp.str());

			g_WeapInfo.push_back(wi);
		}

	}

}


void ReadCharacters(FILE* stream)
{
	char line[256], * value;
	while (fgets(line, 255, stream))
	{
		g_ScriptLine++;
		if (strstr(line, "}")) break;
		if (strstr(line, "{"))
		{
			DinoInfo di;

			while (fgets(line, 255, stream))
			{
				g_ScriptLine++;

				if (strstr(line, "}"))
				{
					//AI_to_CIndex[DinoInfo[TotalC].AI] = TotalC;
					//TotalC++;
					break;
				}

				value = strstr(line, "=");
				if (!value)
					throw script_error("Was expecting member assignment.", "ReadCharacters()", g_ScriptLine);
				value++;

				if (strstr(line, "mass")) di.m_Mass = (float)atof(value);
				if (strstr(line, "length")) di.m_Length = (float)atof(value);
				if (strstr(line, "radius")) di.m_Radius = (float)atof(value);
				if (strstr(line, "health")) di.m_BaseHealth = atoi(value);
				if (strstr(line, "basescore")) di.m_BaseScore = atoi(value);
				if (strstr(line, "ai")) di.m_AI = atoi(value);
				if (strstr(line, "smell")) di.m_SmellK = (float)atof(value);
				if (strstr(line, "hear")) di.m_HearK = (float)atof(value);
				if (strstr(line, "look")) di.m_LookK = (float)atof(value);
				// -> Safety Check
				if (strstr(line, "smellk")) di.m_SmellK = (float)atof(value);
				if (strstr(line, "heark")) di.m_HearK = (float)atof(value);
				if (strstr(line, "lookk")) di.m_LookK = (float)atof(value);
				// <- End
				if (strstr(line, "shipdelta")) di.m_ShDelta = (float)atof(value);
				if (strstr(line, "scale0")) di.m_BaseScale = atoi(value);
				if (strstr(line, "scaleA")) di.m_ScaleA = atoi(value);
				if (strstr(line, "danger")) di.m_DangerCall = true;

				if (strstr(line, "name"))
				{
					value = strstr(line, "'");
					if (!value) throw std::runtime_error("Script loading error");
					{ size_t _vl = strlen(value); while (_vl > 0 && (value[_vl-1] == '\r' || value[_vl-1] == '\n')) value[--_vl] = 0; if (_vl > 0 && value[_vl-1] == '\'') value[--_vl] = 0; }
					di.m_Name = &value[1];
				}

				if (strstr(line, "file"))
				{
					value = strstr(line, "'");
					if (!value) throw std::runtime_error("Script loading error");
					{ size_t _vl = strlen(value); while (_vl > 0 && (value[_vl-1] == '\r' || value[_vl-1] == '\n')) value[--_vl] = 0; if (_vl > 0 && value[_vl-1] == '\'') value[--_vl] = 0; }
					di.m_FilePath = &value[1];
				}

				if (strstr(line, "pic"))
				{
					value = strstr(line, "'");
					if (!value) throw std::runtime_error("Script loading error");
					{ size_t _vl = strlen(value); while (_vl > 0 && (value[_vl-1] == '\r' || value[_vl-1] == '\n')) value[--_vl] = 0; if (_vl > 0 && value[_vl-1] == '\'') value[--_vl] = 0; }
					di.m_PicturePath = &value[1];
				}
			}

			if (di.m_AI >= 10)
			{
				std::stringstream spp;
				spp << "huntdat/menu/pics/dino" << (di.m_AI - 9) << ".tga";
				LoadPicture(di.m_Thumbnail, spp.str());

				spp.str(""); spp.clear();
				spp << "huntdat/menu/pics/dino" << (di.m_AI - 9) << "no.tga";
				if (!LoadPicture(di.m_ThumbnailHidden, spp.str()))
				{
					di.m_ThumbnailHidden = di.m_Thumbnail;
				}
			}

			g_DinoInfo.push_back(di);
		}

	}
}


void ReadAreas(FILE* stream)
{
	char line[256], * value;
	while (fgets(line, 255, stream))
	{
		if (strstr(line, "}")) break;
		if (strstr(line, "{"))
		{
			AreaInfo area;

			while (fgets(line, 255, stream))
			{
				if (strstr(line, "}"))
				{
					break;
				}

				value = strstr(line, "=");
				if (!value)
					throw std::runtime_error("Script loading error");
				value++;

				if (strstr(line, "price")) area.m_Price = atoi(value);
				if (strstr(line, "rank"))  area.m_Rank = atoi(value);

				if (strstr(line, "name"))
				{
					value = strstr(line, "'");
					if (!value) throw std::runtime_error("Script loading error");
					{ size_t _vl = strlen(value); while (_vl > 0 && (value[_vl-1] == '\r' || value[_vl-1] == '\n')) value[--_vl] = 0; if (_vl > 0 && value[_vl-1] == '\'') value[--_vl] = 0; }
					area.m_Name = &value[1];
				}

				if (strstr(line, "pname"))
				{
					value = strstr(line, "'"); if (!value) throw std::runtime_error("Script loading error");
					{ size_t _vl = strlen(value); while (_vl > 0 && (value[_vl-1] == '\r' || value[_vl-1] == '\n')) value[--_vl] = 0; if (_vl > 0 && value[_vl-1] == '\'') value[--_vl] = 0; }
					area.m_ProjectName = &value[1];
				}

				if (strstr(line, "thumbnail"))
				{
					value = strstr(line, "'");
					if (!value) throw std::runtime_error("Script loading error");
					{ size_t _vl = strlen(value); while (_vl > 0 && (value[_vl-1] == '\r' || value[_vl-1] == '\n')) value[--_vl] = 0; if (_vl > 0 && value[_vl-1] == '\'') value[--_vl] = 0; }
					///TODO: Load TPicture
					//strcpy(area.Thumbnail, &value[1]);
				}
			}

			g_AreaInfo.push_back(area);
		}

	}
}


void ReadPrices(FILE* stream)
{
	uint32_t CurA = 0;
	uint32_t CurW = 0;
	uint32_t CurD = 0;
	uint32_t CurU = 0;
	char line[256], * value;
	int dummy = 0;

	// Initialise the `CurD` variable to the first huntable index
	for (uint32_t i = 0; i < g_DinoInfo.size(); i++)
	{
		if (g_DinoInfo.at(i).m_AI == 10)
		{
			CurD = i;
			break;
		}
	}

	while (fgets(line, 255, stream))
	{
		g_ScriptLine++;
		std::string line_str = line;
		if (line_str.empty()) { continue; }
		if (line_str.compare("\n") == 0) { continue; }
		if (line_str.compare("\r\n") == 0) { continue; }
		if (strstr(line, "}")) { break; }

		value = strstr(line, "=");
		if (!value) { continue; }
		value++;

		// TODO: Add in error checking
		//throw script_error("Was expecting member assignment.", "ReadPrices()", g_ScriptLine);

		if (strstr(line, "start")) {
                g_StartCredits = (int)atoi(value);
		}
		else if (strstr(line, "area")) {
			g_AreaInfo.push_back(MakeOldAreaInfo(g_AreaInfo.size() + 1, (int)atoi(value)));
			auto a = g_AreaInfo.end() - 1;
			if (!a->m_Valid)
				g_AreaInfo.pop_back();
		}
		else if (strstr(line, "dino")) {
			g_DinoInfo[CurD].m_Price = (int)atoi(value);
			CurD++;
		}
		else if (strstr(line, "weapon")) {
			g_WeapInfo[CurW].m_Price = (int)atoi(value);
			CurW++;
		}
		else if (strstr(line, "acces")) {
			dummy = atoi(value);// We don't use this right now
			CurU++;
		}
	}
}


void LoadResourcesScript()
{
	FILE* file;
	char line[256];

	// Initialise some things
	g_StartCredits = 100; // Default
	g_ScriptLine = 0;

	file = fopen("huntdat/_res.txt", "r");
	if (!file) {
		throw std::runtime_error("Can't open resources file _res.txt");
		return;
	}

	try
	{
		while (fgets(line, 255, file))
		{
			g_ScriptLine++;

			if (line[0] == '.') break;			//endoffile EOF
			if (line[0] == '#') continue;	//comment
			if (line[0] == ';') continue;	//comment
			//if (strstr(line, "version") ) continue; //TODO: read version
			if (strstr(line, "weapons")) ReadWeapons(file);
			if (strstr(line, "characters")) ReadCharacters(file);
			//if (strstr(line, "areas") ) ReadAreas(file); //TODO: Add areas section to _RES
			if (strstr(line, "prices")) ReadPrices(file);
		}
	}
	catch (script_error& e)
	{
		throw std::runtime_error(e.what());
	}

	fclose(file);
}


void LoadResources()
{
	//TODO use this and ignore old _RES stuff

	// TODO: enable these and use them instead of GDI drawing for the trackbars
	//LoadPicture(g_TrackBar[0], "huntdat/menu/sl_bar.tga");
	//LoadPicture(g_TrackBar[1], "huntdat/menu/sl_but.tga");

	UtilInfo ui;
	ui.m_Name = "Camouflage";
	LoadText(ui.m_Description, "huntdat/menu/txt/camoflag.nfo");
	ui.m_Command = "-camo";
	LoadPicture(ui.m_Thumbnail, "huntdat/menu/pics/equip1.tga");
	g_UtilInfo.push_back(ui);
	ui.m_Description.clear();

	ui.m_Name = "Radar";
	LoadText(ui.m_Description, "huntdat/menu/txt/radar.nfo");
	ui.m_Command = "-radar";
	LoadPicture(ui.m_Thumbnail, "huntdat/menu/pics/equip2.tga");
	g_UtilInfo.push_back(ui);
	ui.m_Description.clear();

	ui.m_Name = "Cover scent";
	LoadText(ui.m_Description, "huntdat/menu/txt/scent.nfo");
	ui.m_Command = "";
	LoadPicture(ui.m_Thumbnail, "huntdat/menu/pics/equip3.tga");
	g_UtilInfo.push_back(ui);
	ui.m_Description.clear();

	ui.m_Name = "Double ammo";
	LoadText(ui.m_Description, "huntdat/menu/txt/double.nfo");
	ui.m_Command = "-double";
	LoadPicture(ui.m_Thumbnail, "huntdat/menu/pics/equip4.tga");
	g_UtilInfo.push_back(ui);
	ui.m_Description.clear();

#ifdef _iceage
	ui.m_Name = "Supply drop";
	LoadText(ui.m_Description, "huntdat/menu/txt/resupply.nfo");
	ui.m_Command = "-supply -resupply";
	LoadPicture(ui.m_Thumbnail, "huntdat/menu/pics/equip5.tga");
	g_UtilInfo.push_back(ui);
	ui.m_Description.clear();
#endif //_iceage

	// TODO: Add observer and tranquiliser information to resolve GitHub issue #16
	g_TranqInfo.m_Name = "Tranquilizer";
	LoadText(g_TranqInfo.m_Description, "huntdat/menu/txt/tranq.nfo");
	g_TranqInfo.m_Command = "-tranq -tranquilizer";

	g_ObserverInfo.m_Name = "Observer";
	LoadText(g_ObserverInfo.m_Description, "huntdat/menu/txt/observe.nfo");
	g_ObserverInfo.m_Command = "-observe -observer";


	LoadWave(g_MenuSound_Go, "huntdat/soundfx/menugo.wav");
	LoadWave(g_MenuSound_Ambient, "huntdat/soundfx/menuamb.wav");
	LoadWave(g_MenuSound_Move, "huntdat/soundfx/menumov.wav");
}


void ReleaseResources()
{
	g_WeapInfo.clear();
	g_DinoInfo.clear();
	g_AreaInfo.clear();
}

void TrophyLoad(Profile& profile, int pr)
{
	//PlayerProfile.RegNumber
	memset(&profile, 0, sizeof(Profile));
	profile.RegNumber = pr;

	std::stringstream fname;
	fname << "trophy" << std::setfill('0') << std::setw(2) << profile.RegNumber << ".sav";

	std::ifstream fs(fname.str(), std::ios::binary);

	if (!fs.is_open()) {
		std::stringstream ss;
		ss << "Unable to find the save file: " << fname.str();
		throw std::runtime_error(ss.str());
		return;
	}

	// Check version
	fs.seekg(0, std::ios::end);
	auto file_size = fs.tellg();

#ifdef _iceage
	if (file_size != 1664)
	{
		ShowErrorMessage("Not a compatible Carnivores: Ice Age save file!");
		fs.close();
		return;
	}
#else
	// 1672 = Profile(1516) + options(40) + KeyMap(80, engine layout with
	// fkSprint/fkAim) + trailing fields(36); matches the renderer's
	// SaveTrophy/LoadTrophy format in this repository. On 64-bit Linux
	// the native struct sizes differ from the 32-bit Windows layout.
#ifdef _linux
	const size_t expected_save_size = sizeof(Profile) + 40 + sizeof(TKeyMap) + 36;
#else
	const size_t expected_save_size = 1672;
#endif
	if (file_size != (std::streampos)expected_save_size)
	{
		ShowErrorMessage("Not a compatible Carnivores 2 save file!");
		fs.close();
		return;
	}
#endif

	fs.seekg(0, std::ios::beg);

	fs.read((char*)&profile, sizeof(Profile));

	fs.read((char*)&g_Options.Aggression, 4);
	fs.read((char*)&g_Options.Density, 4);
	fs.read((char*)&g_Options.Sensitivity, 4);

	fs.read((char*)&g_Options.Resolution, 4);
	fs.read((char*)&g_Options.Fog, 4);
	fs.read((char*)&g_Options.Textures, 4);
	fs.read((char*)&g_Options.ViewRange, 4);
	fs.read((char*)&g_Options.Shadows, 4);
	fs.read((char*)&g_Options.MouseSensitivity, 4);
	fs.read((char*)&g_Options.Brightness, 4);

	fs.read((char*)&g_Options.KeyMap, sizeof(TKeyMap));
	// Migrate saves written with this menu's old defaults (fkSprint/
	// fkAim unbound, fkShow=right mouse) to the engine's semantics.
	if (!g_Options.KeyMap.fkStrafe) g_Options.KeyMap.fkStrafe = VK_MENU;
	if (!g_Options.KeyMap.fkSprint) g_Options.KeyMap.fkSprint = VK_SHIFT;
	if (!g_Options.KeyMap.fkAim) g_Options.KeyMap.fkAim = VK_RBUTTON;
	if (!g_Options.KeyMap.fkShow) g_Options.KeyMap.fkShow = VK_RBUTTON;
	fs.read((char*)&g_Options.MouseInvert, 4);

	fs.read((char*)&g_Options.ScentMode, 4);
	fs.read((char*)&g_Options.CamoMode, 4);
	fs.read((char*)&g_Options.RadarMode, 4);
	fs.read((char*)&g_Options.TranqMode, 4);
	fs.read((char*)&g_Options.AlphaColorKey, 4);

	fs.read((char*)&g_Options.OptSys, 4);
	fs.read((char*)&g_Options.SoundAPI, 4);
	fs.read((char*)&g_Options.RenderAPI, 4);

	// Append any data you want, the original games do not check the file size and stop reading at this point

	//Temporary:
	int r = profile.Rank;
	profile.Rank = RANK_BEGINNER;
	if (profile.Score >= 100) profile.Rank = RANK_ADVANCED;
	if (profile.Score >= 300) profile.Rank = RANK_MASTER;
	if (profile.Score >= 10000) profile.Rank = 1000;

	std::cout << "Profile Loaded." << std::endl;
}


void TrophySave(Profile& profile)
{
	std::stringstream fname;
	fname << "trophy" << std::setfill('0') << std::setw(2) << profile.RegNumber << ".sav";

	int r = profile.Rank;
	profile.Rank = RANK_BEGINNER;
	if (profile.Score >= 100) profile.Rank = RANK_ADVANCED;
	if (profile.Score >= 300) profile.Rank = RANK_MASTER;
	if (profile.Score >= 10000) profile.Rank = 1000;

	/*
	// Taken from Carnivores 1
	if (r != TrophyRoom.Rank) {
		if (profile.Rank == RANK_ADVANCED) MenuState = 112;
		if (profile.Rank == RANK_MASTER) MenuState = 113;
	}*/

	std::ofstream fs(fname.str(), std::ios::binary | std::ios::trunc);

	if (!fs.is_open()) {
		std::cout << "Profile: Error saving trophy!" << std::endl;
		return;
	}

	fs.write((char*)&profile, sizeof(Profile));

	fs.write((char*)&g_Options.Aggression, 4);
	fs.write((char*)&g_Options.Density, 4);
	fs.write((char*)&g_Options.Sensitivity, 4);
	fs.write((char*)&g_Options.Resolution, 4);
	fs.write((char*)&g_Options.Fog, 4);
	fs.write((char*)&g_Options.Textures, 4);
	fs.write((char*)&g_Options.ViewRange, 4);
	fs.write((char*)&g_Options.Shadows, 4);
	fs.write((char*)&g_Options.MouseSensitivity, 4);
	fs.write((char*)&g_Options.Brightness, 4);
	fs.write((char*)&g_Options.KeyMap, sizeof(TKeyMap));
	fs.write((char*)&g_Options.MouseInvert, 4);
	fs.write((char*)&g_Options.ScentMode, 4);
	fs.write((char*)&g_Options.CamoMode, 4);
	fs.write((char*)&g_Options.RadarMode, 4);
	fs.write((char*)&g_Options.TranqMode, 4);
	fs.write((char*)&g_Options.AlphaColorKey, 4);
	fs.write((char*)&g_Options.OptSys, 4);
	fs.write((char*)&g_Options.SoundAPI, 4);
	fs.write((char*)&g_Options.RenderAPI, 4);

	/*
	You can append any data you want to once you remove the check for file size I added,
	in the TrophyLoad(...) function.
	The original games do not check the file size and stop reading at this point
	*/

	std::cout << "Profile Saved." << std::endl;
}


bool ReadTGAFile(const std::string& path, TargaImage& tga)
{
	// linux_fopen: case-insensitive path resolution (std::ifstream
	// would miss mixed-case data paths on Linux).
	FILE* fs = fopen(path.c_str(), "rb");

	if (!fs) {
		std::cout << "Warning: Failed to open TGA file: " << path << std::endl;
		return false;
	}

	if (fread(&tga.m_Header, sizeof(TARGAINFOHEADER), 1, fs) != 1) {
		std::cout << "Warning: Failed to read TGA header: " << path << std::endl;
		fclose(fs);
		return false;
	}

	if (tga.m_Header.tgaColorMapType) {
		std::cout << "Has a color palette: " << path << std::endl;
		fclose(fs);
		return false;
	}

	if (tga.m_Header.tgaImageType != TGA_IMAGETYPE_RGB) {
		std::cout << "Not an RGB image: " << path << std::endl;
		fclose(fs);
		return false;
	}

	if (tga.m_Header.tgaIdentSize) {
		fseek(fs, tga.m_Header.tgaIdentSize, SEEK_CUR); // Skip Ident header
	}

	if (tga.m_Data)
		delete[] tga.m_Data;

	int size = (tga.m_Header.tgaWidth * (tga.m_Header.tgaBits / 8)) * tga.m_Header.tgaHeight;
	tga.m_Data = new uint8_t[size];
	if (fread(tga.m_Data, 1, size, fs) != (size_t)size) {
		std::cout << "Warning: Failed to read TGA data: " << path << std::endl;
		fclose(fs);
		return false;
	}

	fclose(fs);
	return true;
}


bool LoadPicture(Picture& pic, const std::string& fpath)
{
	TargaImage tga;

	if (ReadTGAFile(fpath, tga))
	{

		pic.m_Width = tga.m_Header.tgaWidth;
		pic.m_Height = tga.m_Header.tgaHeight;

		if (pic.m_Data)
			delete[] pic.m_Data;

		pic.m_Data = new uint16_t[pic.m_Width * pic.m_Height];
		memcpy(pic.m_Data, tga.m_Data, pic.m_Width * pic.m_Height * sizeof(uint16_t));

		return true;
	}

	return false;
}


bool LoadText(std::vector<std::string>& txt, const std::string& path)
{
	// linux_fopen (wincompat) resolves backslashes and case -
	// std::ifstream would miss mixed-case paths on Linux.
	FILE* tf = fopen(path.c_str(), "r");

	if (tf)
	{
		char buf[1024];
		while (fgets(buf, sizeof(buf), tf))
		{
			std::string line = buf;
			while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
				line.pop_back();
			txt.push_back(line);
		}
		fclose(tf);
		return true;
	}
	else
	{
		std::cout << "LoadText() : Unable to open text file for reading: '" << path << "'" << std::endl;
	}

	return false;
}


bool LoadWave(SoundFX& sfx, const std::string& path)
{
	FILE* tf = fopen(path.c_str(), "rb");

	if (tf)
	{
		fseek(tf, 36, SEEK_SET);

		char c[5]; c[4] = 0;

		while (true)
		{
			c[0] = (char)fgetc(tf);
			if (c[0] == 'd')
			{
				if (fread(&c[1], 1, 3, tf) != 3) break;
				if (!std::string(c).compare("data")) break;
				else fseek(tf, -3, SEEK_CUR);
			}
			if (feof(tf)) break;
		}

		if (fread(&sfx.m_Length, 4, 1, tf) != 1) sfx.m_Length = 0;

		if (sfx.m_Data)
			delete[] sfx.m_Data;

		sfx.m_Data = new int16_t[sfx.m_Length / sizeof(int16_t)];
		if (sfx.m_Length)
			fread(sfx.m_Data, 1, sfx.m_Length, tf);

		fclose(tf);
		return true;
	}
	else
	{
		std::cout << "LoadWave() : Unable to open .wav file for reading: '" << path << "'" << std::endl;
	}

	return false;
}


void TrophyDelete(uint32_t trophy_index)
{
	std::stringstream fname;
	fname << "trophy" << std::setfill('0') << std::setw(2) << trophy_index << ".sav";
	std::filesystem::path fp = std::filesystem::current_path();
	fp /= std::filesystem::path(fname.str());
	std::cout << "Deleting trophy: \'" << fp << "\'" << std::endl;
	std::filesystem::remove(fp);
}


void Profile::New(const std::string& name, int32_t index)
{
	if (index == -1)
		index = g_ProfileIndex;

	memset(Name, 0, 128);
	memcpy(Name, name.data(), name.length());
	RegNumber = index;
	Score = g_StartCredits;
	Rank = RANK_BEGINNER;
	memset(&Last, 0, sizeof(ProfileStats));
	memset(&Total, 0, sizeof(ProfileStats));
	memset(Body, 0, sizeof(TrophyItem) * 24);
}


void Options::Default()
{
	this->Aggression = 128;
	this->Density = 128;
	this->Sensitivity = 128;
	this->Resolution = 5;
	this->Fog = true;
	this->Textures = 1;
	this->ViewRange = 128;
	this->Shadows = true;
	this->MouseSensitivity = 128;
	this->Brightness = 128;
	// -- Set default controls
	this->KeyMap.fkForward = 'W';
	this->KeyMap.fkBackward = 'S';
	this->KeyMap.fkSLeft = 'A';
	this->KeyMap.fkSRight = 'D';
	this->KeyMap.fkFire = VK_LBUTTON;
	// Right mouse click draws/stows the weapon (retail), and aims
	// while held once drawn (engine toggle is edge-triggered).
	this->KeyMap.fkShow = VK_RBUTTON;
	this->KeyMap.fkJump = VK_SPACE;
	this->KeyMap.fkCall = VK_MENU;
	this->KeyMap.fkBinoc = 'B';
	this->KeyMap.fkCrouch = 'C';
	this->KeyMap.fkRun = 0; // engine hold-to-sprint is fkSprint (below)
	this->KeyMap.fkStrafe = VK_MENU;
	this->KeyMap.fkUp = VK_UP;
	this->KeyMap.fkDown = VK_DOWN;
	this->KeyMap.fkLeft = VK_LEFT;
	this->KeyMap.fkRight = VK_RIGHT;
#ifdef _iceage
	this->KeyMap.fkSupply = 'O';
#endif //_iceage
	this->MouseInvert = false;
	this->ScentMode = false;
	this->CamoMode = false;
	this->RadarMode = false;
	this->TranqMode = false;
	this->AlphaColorKey = 1;
	this->OptSys = 1;
	this->SoundAPI = 0; // Default to software
	this->RenderAPI = 3; // Default to OpenGL (v_gl.ren; falls back to v_soft.ren)
	this->Windowed = GetEnvironmentVariableA("CARNIVORES_WINDOWED", NULL, 0) > 0;
	this->KeyMap.fkSupply = 'Y';
	this->KeyMap.fkSprint = VK_SHIFT;   // hold Shift to sprint (engine)
	this->KeyMap.fkAim = VK_RBUTTON;    // hold right mouse to aim (engine)
}


SoundFX::SoundFX() :
	m_Data(nullptr),
	m_Length(0U),
	m_Frequency(22050U)
{
}


SoundFX::SoundFX(const SoundFX& w)
{
	if (w.m_Length && w.m_Data) {
		m_Data = new int16_t[w.m_Length];
		memcpy(m_Data, w.m_Data, w.m_Length);
	}

	m_Length = w.m_Length;
	m_Frequency = w.m_Frequency;
}


SoundFX::~SoundFX()
{
	if (m_Data)
		delete[] m_Data;
}


Picture::Picture() :
	m_Width(0),
	m_Height(0),
	m_Data(nullptr)
{}


Picture::Picture(const Picture& p)
{
	m_Data = nullptr;

	if (p.m_Width && p.m_Height && p.m_Data) {
		m_Data = new uint16_t[p.m_Width * p.m_Height];
		memcpy(m_Data, p.m_Data, (p.m_Width * 2) * p.m_Height);
	}

	m_Width = p.m_Width;
	m_Height = p.m_Height;
}


Picture::~Picture()
{
	if (m_Data)
		delete[] m_Data;
}


Picture& Picture::operator= (const Picture& rhs)
{
	m_Data = nullptr;

	if (rhs.m_Width && rhs.m_Height && rhs.m_Data) {
		m_Data = new uint16_t[rhs.m_Width * rhs.m_Height];
		memcpy(m_Data, rhs.m_Data, (rhs.m_Width * 2u) * rhs.m_Height);
	}

	m_Width = rhs.m_Width;
	m_Height = rhs.m_Height;

	return *this;
}

bool Picture::IsValid() const
{
	return (m_Width > 0 && m_Height > 0 && m_Data);
}
