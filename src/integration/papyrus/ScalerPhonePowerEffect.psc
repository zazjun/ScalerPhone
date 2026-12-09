Scriptname ScalerPhonePowerEffect extends ActiveMagicEffect

Event OnEffectStart(Actor akTarget, Actor akCaster)
    ScalerPhoneNative.RequestToggle(akCaster, akTarget)
    Dispel()
EndEvent
