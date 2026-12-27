extends Node2D

var plugin: AudioPluginHostInstance


func _ready():
	AudioPluginHostServer.plugin_ready.connect(_on_plugin_ready)


func _on_plugin_ready(instance_name: String):
	if instance_name != "Main":
		return
	plugin = AudioPluginHostServer.get_instance(instance_name)
	if plugin == null:
		return
	plugin.note_on(0, 0, 60, 100)
	await get_tree().create_timer(1.0).timeout
	if is_instance_valid(plugin):
		plugin.note_off(0, 0, 60)
