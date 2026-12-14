#include "stdafx.h"
#include "python_integration_d20_action.h"
#include <gamesystems/gamesystems.h>
#include <gamesystems/objects/objsystem.h>
#include "python_object.h"
#include "python/python_integration_spells.h"

#include <pybind11/embed.h>
#include <pybind11/cast.h>

#include "d20.h"
#include "action_sequence.h"
#include "float_line.h"
#include "ui/ui_picker.h"
#include <turn_based.h>
#include "obj.h"
#include "critter.h"
#include "combat.h"
#include "radialmenu.h"
#include "gamesystems/d20/d20_help.h"

namespace py = pybind11;

template <> class py::detail::type_caster<objHndl> {
public:
	bool load(handle src, bool) {
		value = PyObjHndl_AsObjHndl(src.ptr());
		success = true;
		return true;
	}

	static handle cast(const objHndl &src, return_value_policy /* policy */, handle /* parent */) {
		return PyObjHndl_Create(src);
	}

	PYBIND11_TYPE_CASTER(objHndl, _("objHndl"));
protected:
	bool success = false;
};
PythonD20ActionIntegration pythonD20ActionIntegration;

/*
	Radial menu access for Python UI mods (e.g. an action bar).
	A radial entry is identified by its index plus a key, because indices can shift when the menu is rebuilt.
*/
namespace {
	struct RadialEntryKey {
		int actionType = 0, data1 = 0, spellEnum = 0, spellClass = 0, spellLevel = 0, invIdx = 0;
	};

	RadialEntryKey GetRadialEntryKey(const RadialMenuEntry& entry) {
		RadialEntryKey key;
		key.actionType = (int)entry.d20ActionType;
		key.data1 = entry.d20ActionData1;
		auto spData = entry.d20SpellData; // Extract is not const
		MetaMagicData mmData;
		spData.Extract(&key.spellEnum, nullptr, &key.spellClass, &key.spellLevel, &key.invIdx, &mmData);
		return key;
	}

	bool RadialEntryKeyEquals(const RadialEntryKey& a, const RadialEntryKey& b) {
		return a.actionType == b.actionType && a.data1 == b.data1 && a.spellEnum == b.spellEnum
			&& a.spellClass == b.spellClass && a.spellLevel == b.spellLevel && a.invIdx == b.invIdx;
	}

	// Rebuilds the radial menu so it reflects the current state (spells left, items etc.),
	// unless the player has a radial menu open right now.
	RadialMenu* GetFreshRadialMenu(objHndl handle) {
		if (!handle || !objSystem->IsValidHandle(handle) || !objects.IsPlayerControlled(handle))
			return nullptr;
		if (!radialMenus.ActiveRadialMenuHasActiveNode()) {
			critterSys.BuildRadialMenu(handle);
		}
		return (RadialMenu*)radialMenus.GetForObj(handle);
	}
}


PYBIND11_EMBEDDED_MODULE(tpactions, m) {
	m.doc() = "Temple+ D20 Actions module, used for handling of D20 actions & action sequencing.";

	m.def("cur_seq_reset", [](objHndl handle) {
		actSeqSys.curSeqReset(handle);
		}, "Resets current sequence (action num, path queries etc) and assigns it to obj");

	py::class_<ActnSeq>(m, "ActionSequence", R"(Describes a D20 action sequence.)")
		.def_readwrite("cur_idx", &ActnSeq::d20aCurIdx)
		.def_readwrite("performer", &ActnSeq::performer)
		.def_readwrite("tb_status", &ActnSeq::tbStatus)
		.def_readwrite("target", &ActnSeq::targetObj)
		.def_readwrite("spell_packet", &ActnSeq::spellPktBody)
		.def_readwrite("spell_action", &ActnSeq::d20Action)
		.def("add_action", [](ActnSeq & actSeq, D20Actn & d20a){
			actSeq.d20ActArray[actSeq.d20ActArrayNum++] = d20a;
		})
		;

	py::class_<PickerArgs>(m, "PickerArgs")
		.def_readwrite("spell_enum", &PickerArgs::spellEnum)
		.def_readwrite("caster", &PickerArgs::caster)
		.def_readwrite("mode_target", &PickerArgs::modeTarget)
		.def_readwrite("max_targets", &PickerArgs::maxTargets)
		.def_readwrite("min_targets", &PickerArgs::minTargets)
		.def_readwrite("range", &PickerArgs::range)
		.def_readwrite("inc_flags", &PickerArgs::incFlags)
		.def_readwrite("exc_flags", &PickerArgs::excFlags)
		.def("get_base_mode_target", &PickerArgs::GetBaseModeTarget)
		.def("set_mode_target_flag", &PickerArgs::SetModeTargetFlag)
		.def("is_mode_target_flag_set", &PickerArgs::IsModeTargetFlagSet)
			;

	py::enum_<UiPickerType>(m, "ModeTarget", py::module_local())
		.value("Single", UiPickerType::Single)
		.value("Cone", UiPickerType::Cone)
		.value("Area", UiPickerType::Area)
		.value("Personal", UiPickerType::Personal)
		.value("Ray", UiPickerType::Ray)
		.value("Wall", UiPickerType::Wall)
		.value("EndEarlyMulti", UiPickerType::EndEarlyMulti)
		.value("OnceMulti", UiPickerType::OnceMulti)
		.value("Any30Feet", UiPickerType::Any30Feet)
		.value("PickOrigin", UiPickerType::PickOrigin)
		;

	m.def("add_to_seq", [](D20Actn & d20a, ActnSeq & actSeq){
		actSeq.d20ActArray[actSeq.d20ActArrayNum++] = d20a;
	});

	m.def("get_new_spell_id", []()->int{
		return spellSys.GetNewSpellId();
	});

	m.def("register_spell_cast", [](SpellPacketBody &spellPkt, int spellId){
		spellSys.RegisterSpell(spellPkt, spellId);
	});

	m.def("trigger_spell_effect", [](int spellId){
		pySpellIntegration.SpellTrigger(spellId, SpellEvent::SpellEffect);
	});
	m.def("trigger_spell_projectile", [](int spellId, objHndl projectile) {

		auto projectileIdx = -1;
		
		SpellPacketBody pkt(spellId);
		if (!pkt.spellEnum){
			logger->debug("trigger_spell_projectile: Unable to retrieve spell packet!");
			return FALSE;
		}

		int spellEnum = pkt.spellEnum;

		SpellEntry spEntry(spellEnum);
		if (!spEntry.projectileFlag)
			return FALSE;

		pySpellIntegration.SpellSoundPlay(&pkt, SpellEvent::SpellStruck);

		// get the projectileIdx
		for (auto i = 0; i< 5; i++) {
			if (pkt.projectiles[i] == projectile) {
				projectileIdx = i;
				break;
			}
		}

		if (projectileIdx < 0) {
			logger->error("ProjectileHitSpell: Projectile not found!");
			return FALSE;
		}

		pySpellIntegration.SpellTriggerProjectile(spellId, SpellEvent::EndProjectile, projectile, projectileIdx);

		spellSys.GetSpellPacketBody(spellId, &pkt); // update spell if altered by the above

		spellSys.UpdateSpellPacket(pkt);
		pySpellIntegration.UpdateSpell(pkt.spellId);

		return TRUE;
	});

	m.def("get_cur_seq", []()->ActnSeq &{
		return **actSeqSys.actSeqCur;
	});
	
	m.def("get_current_tb_actor", []()->objHndl {
		auto actor = tbSys.turnBasedGetCurrentActor();
		if (!actor || !objSystem->IsValidHandle(actor))
			return objHndl::null;
		return actor;
		});

	m.def("radial_entries", [](objHndl handle)->py::list {
		py::list result; // built by hand: this file does not include pybind11/stl.h
		auto radMenu = GetFreshRadialMenu(handle);
		if (!radMenu)
			return result;
		for (int i = 0; i < radMenu->nodeCount; i++) {
			auto& node = radMenu->nodes[i];
			auto& entry = node.entry;
			auto key = GetRadialEntryKey(entry);
			int value = -1;
			if ((entry.type == RadialMenuEntryType::Toggle || entry.type == RadialMenuEntryType::Slider
				|| entry.type == RadialMenuEntryType::Choice) && entry.actualArg) {
				value = *reinterpret_cast<int*>(entry.actualArg); // same as PythonActionCallback
			}
			result.append(py::make_tuple(i, node.parent, (int)entry.type, key.actionType, key.data1,
				key.spellEnum, key.spellClass, key.spellLevel, key.invIdx, value,
				py::bytes(entry.text ? entry.text : ""), entry.minArg, entry.maxArg));
		}
		return result;
	}, "Lists the radial menu entries of a party member as tuples: (index, parent_index, entry_type, action_type, data1, spell_enum, spell_class, spell_level, inv_idx, value, text, min_value, max_value). entry_type: 0 action, 1 slider, 2 toggle, 3 choice, 4 parent. value is the current toggle/slider value, otherwise -1.");

	m.def("radial_activate", [](objHndl handle, int nodeIdx, int actionType, int data1, int spellEnum, int spellClass, int spellLevel, int invIdx)->int {
		// Activates a radial menu action entry the same way a radial menu hotkey does:
		// actions that need a target open the normal targeting picker.
		if (combatSys.isCombatActive() && tbSys.turnBasedGetCurrentActor() != handle)
			return AEC_INVALID_ACTION; // only the character whose turn it is may act
		auto radMenu = GetFreshRadialMenu(handle);
		if (!radMenu)
			return AEC_INVALID_ACTION;

		RadialEntryKey wanted;
		wanted.actionType = actionType; wanted.data1 = data1; wanted.spellEnum = spellEnum;
		wanted.spellClass = spellClass; wanted.spellLevel = spellLevel; wanted.invIdx = invIdx;

		auto isMatch = [&](int idx) {
			auto& entry = radMenu->nodes[idx].entry;
			return entry.type == RadialMenuEntryType::Action && entry.callback != nullptr
				&& RadialEntryKeyEquals(GetRadialEntryKey(entry), wanted);
		};
		int found = -1;
		if (nodeIdx >= 0 && nodeIdx < radMenu->nodeCount && isMatch(nodeIdx)) {
			found = nodeIdx;
		} else {
			for (int i = 0; i < radMenu->nodeCount; i++) {
				if (isMatch(i)) { found = i; break; }
			}
		}
		if (found < 0)
			return AEC_INVALID_ACTION;

		// same steps as RadialMenus::RadialMenuKeypressHandler
		actSeqSys.TurnBasedStatusInit(handle);
		actSeqSys.ActSeqSpellReset();
		actSeqSys.curSeqReset(handle);
		d20Sys.GlobD20ActnInit();
		auto& entry = radMenu->nodes[found].entry;
		if (!entry.callback(handle, &entry)) {
			radialMenus.ClearActiveRadialMenu();
			return AEC_INVALID_ACTION;
		}
		auto result = actSeqSys.ActionAddToSeq();
		actSeqSys.sequencePerform();
		radialMenus.ClearActiveRadialMenu();
		return result;
	}, py::arg("obj"), py::arg("index"), py::arg("action_type"), py::arg("data1"),
		py::arg("spell_enum"), py::arg("spell_class"), py::arg("spell_level"), py::arg("inv_idx"),
		"Activates a radial menu action entry like a radial hotkey does (opens the targeting picker if needed). Pass the values returned by radial_entries. Returns an action error code: 0 = done, 9 = waiting for a target (picker shown), others = failed.");

	m.def("radial_set_value", [](objHndl handle, int nodeIdx, py::bytes textBytes, int newValue)->int {
		// Sets a radial menu toggle, slider or choice the same way the radial menu does:
		// by writing the value into the condition argument the entry is linked to.
		auto radMenu = GetFreshRadialMenu(handle);
		if (!radMenu)
			return -1;
		std::string wantedText = textBytes;
		auto isMatch = [&](int idx) {
			auto& entry = radMenu->nodes[idx].entry;
			if (entry.type != RadialMenuEntryType::Toggle && entry.type != RadialMenuEntryType::Slider
				&& entry.type != RadialMenuEntryType::Choice)
				return false;
			return entry.actualArg != 0 && entry.text && wantedText == entry.text;
		};
		int found = -1;
		if (nodeIdx >= 0 && nodeIdx < radMenu->nodeCount && isMatch(nodeIdx)) {
			found = nodeIdx;
		} else {
			for (int i = 0; i < radMenu->nodeCount; i++) {
				if (isMatch(i)) { found = i; break; }
			}
		}
		if (found < 0)
			return -1;
		auto& entry = radMenu->nodes[found].entry;
		auto value = newValue;
		if (entry.type == RadialMenuEntryType::Toggle)
			value = value ? 1 : 0;
		else {
			if (value < entry.minArg) value = entry.minArg;
			if (value > entry.maxArg) value = entry.maxArg;
		}
		*reinterpret_cast<int*>(entry.actualArg) = value;
		return value;
	}, py::arg("obj"), py::arg("index"), py::arg("text"), py::arg("value"),
		"Sets a radial menu toggle, slider or choice (index and text from radial_entries). Returns the value set, or -1 if the entry was not found.");

	m.def("radial_show_help", [](objHndl handle, int nodeIdx, py::bytes textBytes)->int {
		// Opens the game's help window on the radial entry's help topic (same text as the radial menu's help).
		auto radMenu = GetFreshRadialMenu(handle);
		if (!radMenu)
			return -1;
		std::string wantedText = textBytes;
		auto isMatch = [&](int idx) {
			auto& entry = radMenu->nodes[idx].entry;
			return entry.text && wantedText == entry.text;
		};
		int found = -1;
		if (nodeIdx >= 0 && nodeIdx < radMenu->nodeCount && isMatch(nodeIdx)) {
			found = nodeIdx;
		} else {
			for (int i = 0; i < radMenu->nodeCount; i++) {
				if (isMatch(i)) { found = i; break; }
			}
		}
		if (found < 0)
			return -1;
		auto helpId = radMenu->nodes[found].entry.helpId;
		if (!helpId)
			return 0;
		helpSys.PresentWikiHelpWindow(helpId);
		return 1;
	}, py::arg("obj"), py::arg("index"), py::arg("text"),
		"Opens the help window for a radial menu entry (index and text from radial_entries). Returns 1 if shown, 0 if the entry has no help topic, -1 if not found.");

	m.def("action_cost_from_spell_casting_time", [](int castingTimeType)->std::tuple<int, int> {
		int hourglassCost = 0;
		auto result = d20Sys.CombatActionCostFromSpellCastingTime(castingTimeType, hourglassCost);
		std::tuple<int, int> ret( {(int)result, hourglassCost} ) ;
		return ret;
		}
	);
}

PythonD20ActionIntegration::PythonD20ActionIntegration()
	:PythonIntegration("rules\\d20_actions\\action*.py", "(action(\\d{3,}).*)\\.py"){
}

void PythonD20ActionIntegration::GetActionEnums(std::vector<int>& actionEnums){

	for (auto it : mScripts){
		actionEnums.push_back(it.first);
	}
}

std::string PythonD20ActionIntegration::GetActionName(int actionEnum){
	auto actionSpecEntry = mScripts.find(actionEnum);
	if (actionSpecEntry == mScripts.end())
		return fmt::format(""); 

	return RunScriptStringResult(actionSpecEntry->second.id, (EventId)D20ActionSpecFunc::GetActionName, nullptr);
}



int PythonD20ActionIntegration::GetInt(int actionEnum, D20ActionSpecFunc specType, int defaultVal){
	auto actionSpecEntry = mScripts.find(actionEnum);
	if (actionSpecEntry == mScripts.end())
		return defaultVal; 

	return RunScriptDefault0(actionSpecEntry->second.id, (EventId)specType, nullptr);
}

int PythonD20ActionIntegration::GetActionDefinitionFlags(int actionEnum){
	return GetInt(actionEnum, D20ActionSpecFunc::GetActionDefinitionFlags);
}

int PythonD20ActionIntegration::GetTargetingClassification(int actionEnum){
	return GetInt(actionEnum, D20ActionSpecFunc::GetTargetingClassification);
}

void PythonD20ActionIntegration::ModifyPicker(int actionEnum, PickerArgs * pickArgs){
	auto actionSpecEntry = mScripts.find(actionEnum);
	if (actionSpecEntry == mScripts.end()) {
		return;
	}

	py::object pbPicker = py::cast(pickArgs);

	auto dispPyArgs = Py_BuildValue("(O)", pbPicker.ptr());

	auto result = (ActionErrorCode)RunScriptDefault0(actionSpecEntry->second.id, (EventId)D20ActionSpecFunc::ModifyPicker, dispPyArgs);

	Py_DECREF(dispPyArgs);

	return;
}

ActionCostType PythonD20ActionIntegration::GetActionCostType(int actionEnum){
	return (ActionCostType)GetInt(actionEnum, D20ActionSpecFunc::GetActionCostType);
}

ActionErrorCode PythonD20ActionIntegration::PyAddToSeq(int actionEnum, D20Actn * d20a, ActnSeq * actSeq, TurnBasedStatus * tbStat){

	auto actionSpecEntry = mScripts.find(actionEnum);
	if (actionSpecEntry == mScripts.end()){
		if (d20a->d20APerformer){
			floatSys.floatMesLine(d20a->d20APerformer, 1, FloatLineColor::Red, fmt::format("Could not find script file {}", actionEnum).c_str());
		}
		return AEC_INVALID_ACTION;
	}
		

	py::object pbD20A = py::cast(d20a);
	py::object pbActSeq = py::cast(actSeq);
	py::object pbTbStat = py::cast(tbStat);

	
	auto dispPyArgs = Py_BuildValue("(OOO)", pbD20A.ptr(), pbActSeq.ptr(), pbTbStat.ptr());

	
	auto result = (ActionErrorCode)RunScriptDefault0(actionSpecEntry->second.id, (EventId)D20ActionSpecFunc::AddToSequence, dispPyArgs);

	Py_DECREF(dispPyArgs);

	return result;

}

BOOL PythonD20ActionIntegration::PyProjectileHit(int actionEnum, D20Actn * d20a, objHndl projectile, objHndl obj2)
{
	auto actionSpecEntry = mScripts.find(actionEnum);
	if (actionSpecEntry == mScripts.end())
		return FALSE;

	py::object pbD20A = py::cast(d20a);
	py::object pbActSeq = py::cast(projectile);
	py::object pbTbStat = py::cast(obj2);
	auto pyProjectile = PyObjHndl_Create(projectile);
	auto pyObj2 = PyObjHndl_Create(obj2);


	auto dispPyArgs = Py_BuildValue("(OOO)", pbD20A.ptr(), pyProjectile, pyObj2);

	Py_DECREF(pyProjectile);
	Py_DECREF(pyObj2);

	auto result = RunScriptDefault0(actionSpecEntry->second.id, (EventId)D20ActionSpecFunc::ProjectileHit, dispPyArgs);

	Py_DECREF(dispPyArgs);

	return result;
}


static std::map<D20ActionSpecFunc, std::string> D20ActionSpecFunctions = {

	{ D20ActionSpecFunc::GetActionDefinitionFlags,"GetActionDefinitionFlags"},
	{ D20ActionSpecFunc::GetActionName,"GetActionName" },
	{ D20ActionSpecFunc::GetTargetingClassification,"GetTargetingClassification" },
	{ D20ActionSpecFunc::GetActionCostType,"GetActionCostType" },
	{ D20ActionSpecFunc::AddToSequence,"AddToSequence" },
	{ D20ActionSpecFunc::ModifyPicker,"ModifyPicker" },
	{ D20ActionSpecFunc::ProjectileHit,"ProjectileHit" },
	
	
};

const char* PythonD20ActionIntegration::GetFunctionName(EventId evt) {
	auto _evt = (D20ActionSpecFunc)evt;
	return D20ActionSpecFunctions[_evt].c_str();
}
