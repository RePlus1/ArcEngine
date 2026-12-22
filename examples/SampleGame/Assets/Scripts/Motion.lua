local Motion = {}

function Motion.direction()
    local x, y = Input.get_axis('MoveX'), Input.get_axis('MoveY')
    local length = math.sqrt(x * x + y * y)
    if length > 0 then return x / length, y / length end
    return 0, 0
end

return Motion
