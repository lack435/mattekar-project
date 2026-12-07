#include "AcInventoryTransferPolicy.h"

int main()
{
	AcInventoryTransferPolicyInput input{};
	input.action = AC_INVENTORY_TRANSFER_POLICY_GIVE;
	input.source_iid = 100u;
	input.target_iid = 700u;
	input.player_iid = 500u;
	input.quantity = 4u;
	input.stack_size = 10u;
	AcInventoryTransferPolicyDecision decision =
		AcInventoryEvaluateTransfer(input);
	if (!decision.allowed || decision.error != AC_INVENTORY_TRANSFER_POLICY_OK)
		return 1;

	input.protected_item = true;
	decision = AcInventoryEvaluateTransfer(input);
	if (decision.allowed || !decision.requires_force ||
		decision.error != AC_INVENTORY_TRANSFER_POLICY_PROTECTED ||
		(decision.reasons & AC_INVENTORY_TRANSFER_REASON_PROTECTED) == 0u)
		return 3;
	input.force_protected = true;
	decision = AcInventoryEvaluateTransfer(input);
	if (decision.allowed || decision.requires_force ||
		!decision.requires_confirmation ||
		decision.error != AC_INVENTORY_TRANSFER_POLICY_CONFIRMATION_REQUIRED)
		return 4;
	input.confirmed = true;
	decision = AcInventoryEvaluateTransfer(input);
	if (!decision.allowed) return 5;

	input = AcInventoryTransferPolicyInput{};
	input.action = AC_INVENTORY_TRANSFER_POLICY_DROP;
	input.source_iid = 100u;
	input.player_iid = 500u;
	input.quantity = 10u;
	input.stack_size = 10u;
	input.drop_confirmation_level = 2u;
	decision = AcInventoryEvaluateTransfer(input);
	if (decision.allowed || !decision.requires_confirmation ||
		(decision.reasons & AC_INVENTORY_TRANSFER_REASON_EVERY_DROP) == 0u)
		return 6;
	input.confirmed = true;
	decision = AcInventoryEvaluateTransfer(input);
	if (!decision.allowed) return 7;

	input.drop_confirmation_level = 0u;
	input.confirmed = false;
	decision = AcInventoryEvaluateTransfer(input);
	if (!decision.allowed || decision.requires_confirmation) return 8;

	input.equipped = true;
	input.drop_confirmation_level = 1u;
	decision = AcInventoryEvaluateTransfer(input);
	if (decision.allowed || !decision.requires_confirmation ||
		(decision.reasons & AC_INVENTORY_TRANSFER_REASON_EQUIPPED) == 0u)
		return 9;

	input.equipped = false;
    input.rarity_known = true;
    input.rare_id = 3u;
    input.rare_id_threshold = 2u;
	input.value_known = true;
	input.base_value = 300000u;
	input.high_value_threshold = 250000u;
	decision = AcInventoryEvaluateTransfer(input);
	if (decision.allowed ||
		(decision.reasons & AC_INVENTORY_TRANSFER_REASON_RARE) == 0u ||
        (decision.reasons & AC_INVENTORY_TRANSFER_REASON_HIGH_VALUE) == 0u)
        return 10;

    input.rarity_known = false;
    input.value_known = false;
    decision = AcInventoryEvaluateTransfer(input);
    if (!decision.allowed || decision.requires_confirmation ||
        (decision.reasons & (AC_INVENTORY_TRANSFER_REASON_RARE |
                             AC_INVENTORY_TRANSFER_REASON_HIGH_VALUE)) != 0u)
        return 13;
    input.rarity_known = true;
    input.value_known = true;

    input.quantity = 11u;
	decision = AcInventoryEvaluateTransfer(input);
	if (decision.error != AC_INVENTORY_TRANSFER_POLICY_INVALID_QUANTITY)
		return 11;
	input.quantity = 1u;
	input.target_iid = 700u;
	decision = AcInventoryEvaluateTransfer(input);
	if (decision.error != AC_INVENTORY_TRANSFER_POLICY_INVALID_TARGET)
		return 12;

	return 0;
}
